// The Linux side of host.h, and the few things the app itself needs from Linux.
#define _GNU_SOURCE
#include <dbus/dbus.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <turbojpeg.h>
#include <unistd.h>
#include "host.h"

// ---- files ----
const u8 *host_map(const char *path, size_t *len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC); struct stat s; void *p = MAP_FAILED;
    if (fd < 0) return NULL;
    if (!fstat(fd, &s) && s.st_size > 0) p = mmap(NULL, (size_t)s.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return NULL;
    *len = (size_t)s.st_size;
    return p;
}
void host_unmap(const u8 *p, size_t len) { munmap((void *)p, len); }
FILE *host_open(const char *path, const char *mode) { return fopen(path, mode); }

i64 papercut_stat(const u8 *s, size_t n, int when) {
    char *p = text(s, n); struct stat st; int bad = stat(p, &st); free(p);
    return bad ? -1 : when ? (i64)st.st_mtime : (i64)st.st_size;
}
int papercut_rename(const u8 *a, size_t an, const u8 *b, size_t bn) { char *x = text(a, an), *y = text(b, bn); int ok = !rename(x, y); free(x); free(y); return ok; }
int papercut_delete(const u8 *s, size_t n) { char *p = text(s, n); int ok = !unlink(p); free(p); return ok; }
int papercut_remove_dir(const u8 *s, size_t n) { char *p = text(s, n); int ok = !rmdir(p); free(p); return ok; }
// The AppImage has ffmpeg as a normal file, so there is nothing to unpack.
int papercut_unpack(const u8 *s, size_t n) { char *p = text(s, n); int ok = !access(p, X_OK); free(p); return ok; }

// ---- pictures ----
int host_jpeg(const u8 *data, size_t len, u8 *out, size_t cap, int *w, int *h) {
    static tjhandle tj; int sub, space;
    if (!tj && !(tj = tjInitDecompress())) return 0;
    if (tjDecompressHeader3(tj, data, len, w, h, &sub, &space) || (size_t)*w * *h * 4 > cap) return 0;
    return !tjDecompress2(tj, data, len, out, *w, *w * 4, *h, TJPF_RGBA, 0) || tjGetErrorCode(tj) == TJERR_WARNING;
}

// ---- time and sound ----
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
void host_lock(void) { pthread_mutex_lock(&lock); }
void host_unlock(void) { pthread_mutex_unlock(&lock); }
double host_seconds(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec / 1e9; }
void papercut_sleep(uint32_t ms) { struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000}; while (nanosleep(&t, &t) && errno == EINTR) {} }

// ALSA is opened when it is first needed; PipeWire and PulseAudio both answer to it.
typedef void PCM;
static struct {
    int (*open)(PCM **, const char *, int, int);
    int (*params)(PCM *, int, int, unsigned, unsigned, int, unsigned);
    long (*write)(PCM *, const void *, unsigned long);
    int (*recover)(PCM *, int, int); int (*delay)(PCM *, long *); int (*drop)(PCM *); int (*close)(PCM *);
} alsa;
static PCM *dev; static pthread_t player; static atomic_int stopping, sounding; static _Atomic i64 heard;

static int alsa_ready(void) {
    static int tried;
    if (!tried) {
        tried = -1; void *l = dlopen("libasound.so.2", RTLD_NOW);
        if (l) {
            *(void **)&alsa.open = dlsym(l, "snd_pcm_open"); *(void **)&alsa.params = dlsym(l, "snd_pcm_set_params");
            *(void **)&alsa.write = dlsym(l, "snd_pcm_writei"); *(void **)&alsa.recover = dlsym(l, "snd_pcm_recover");
            *(void **)&alsa.delay = dlsym(l, "snd_pcm_delay"); *(void **)&alsa.drop = dlsym(l, "snd_pcm_drop"); *(void **)&alsa.close = dlsym(l, "snd_pcm_close");
            if (alsa.open && alsa.params && alsa.write && alsa.recover && alsa.delay && alsa.drop && alsa.close) tried = 1;
        }
    }
    return tried > 0;
}
static void *feed(void *unused) {
    (void)unused; static int16_t pcm[1024]; i64 sent = 0; int bad = 0;
    while (!stopping) {
        mix_next(pcm, 512);
        for (long done = 0; done < 512 && !stopping;) {
            long n = alsa.write(dev, pcm + done * 2, (unsigned long)(512 - done));
            if (n < 0) { if (++bad > 20 || alsa.recover(dev, (int)n, 1) < 0) { sounding = 0; return NULL; } continue; }
            bad = 0; done += n; sent += n;
        }
        long wait = 0; if (alsa.delay(dev, &wait) < 0 || wait < 0) wait = 0;
        heard = sent > wait ? sent - wait : 0;
    }
    return NULL;
}
void host_audio_start(void) {
    dev = NULL; stopping = 0; sounding = 0; heard = 0;
    // 0 playback, 2 S16_LE, 3 interleaved.
    if (!alsa_ready() || alsa.open(&dev, "default", 0, 0) < 0) { dev = NULL; return; }
    if (alsa.params(dev, 2, 3, 2, RATE, 1, 80000) < 0) { alsa.close(dev); dev = NULL; return; }
    sounding = 1;
    if (pthread_create(&player, NULL, feed, NULL)) { sounding = 0; alsa.close(dev); dev = NULL; }
}
void host_audio_stop(void) { if (!dev) return; stopping = 1; pthread_join(player, NULL); alsa.drop(dev); alsa.close(dev); dev = NULL; sounding = 0; }
i64 host_audio_played(void) { return sounding ? heard : -1; }

// ---- other programs ----
#define JOBS 16
static pid_t jobs[JOBS];
static char **split_args(char *all, int *count) {
    int n = 1; for (char *c = all; *c; c++) n += *c == 0x1f;
    char **v = calloc((size_t)n + 1, sizeof *v); int i = 0;
    for (char *p = all; p && v;) { v[i++] = p; p = strchr(p, 0x1f); if (p) *p++ = 0; }
    *count = n; return v;
}
int papercut_run(const u8 *args, size_t an, const u8 *cwd, size_t cn, const u8 *log, size_t ln) {
    int slot = 0, n; while (slot < JOBS && jobs[slot]) slot++;
    if (slot == JOBS) return -1;
    char *all = text(args, an), *dir = text(cwd, cn), *lp = text(log, ln), **v = split_args(all, &n);
    int out = open(lp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644), in = open("/dev/null", O_RDONLY | O_CLOEXEC);
    pid_t me = getpid(), pid = access(v[0], X_OK) || out < 0 ? -1 : fork();
    if (!pid) {
        // Ends together with the app.
        prctl(PR_SET_PDEATHSIG, SIGKILL); if (getppid() != me) _exit(127);
        if (chdir(dir) || nice(5) == -2) _exit(127);
        dup2(in, 0); dup2(out, 1); dup2(out, 2); execv(v[0], v); _exit(127);
    }
    if (out >= 0) close(out);
    if (in >= 0) close(in);
    free(v); free(all); free(dir); free(lp);
    if (pid < 0) return -1;
    jobs[slot] = pid; return slot;
}
// Moves a finished file in a process of its own, since another disk means copying all of it.
int papercut_place(const u8 *a, size_t an, const u8 *p, size_t pn, const u8 *b, size_t bn) {
    int slot = 0; while (slot < JOBS && jobs[slot]) slot++;
    if (slot == JOBS) return -1;
    char *from = text(a, an), *part = text(p, pn), *to = text(b, bn); pid_t me = getpid(), pid = fork();
    if (!pid) {
        static char buf[1 << 20]; prctl(PR_SET_PDEATHSIG, SIGKILL); if (getppid() != me) _exit(1);
        if (!rename(from, to)) _exit(0);
        int in = open(from, O_RDONLY | O_CLOEXEC), out = open(part, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644); ssize_t g = -1;
        if (in < 0 || out < 0) _exit(1);
        while ((g = read(in, buf, sizeof buf)) > 0) for (ssize_t d = 0, w; d < g; d += w) if ((w = write(out, buf + d, (size_t)(g - d))) <= 0) _exit(1);
        if (g || fsync(out) || close(out) || rename(part, to)) _exit(1);
        unlink(from); _exit(0);
    }
    free(from); free(part); free(to);
    if (pid < 0) return -1;
    jobs[slot] = pid; return slot;
}
int papercut_can_write(const u8 *s, size_t n) {
    char *p = text(s, n), t[PATH_MAX]; snprintf(t, sizeof t, "%s.%d.try", p, (int)getpid()); free(p);
    int fd = open(t, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600); if (fd < 0) return 0;
    close(fd); unlink(t); return 1;
}
int papercut_poll(int j) {
    int st; if (j < 0 || j >= JOBS || !jobs[j]) return 1;
    pid_t r = waitpid(jobs[j], &st, WNOHANG);
    if (!r || (r < 0 && errno == EINTR)) return -1;
    jobs[j] = 0; return r > 0 && WIFEXITED(st) && !WEXITSTATUS(st) ? 0 : 1;
}
void papercut_kill(int j) { if (j >= 0 && j < JOBS && jobs[j]) { kill(jobs[j], SIGKILL); waitpid(jobs[j], NULL, 0); jobs[j] = 0; } }

// Starts a desktop helper and forgets about it.
static void detach(char *const v[]) {
    pid_t p = fork();
    if (!p) { if (fork()) _exit(0); setsid(); int z = open("/dev/null", O_RDWR); dup2(z, 0); dup2(z, 1); dup2(z, 2); execvp(v[0], v); _exit(127); }
    if (p > 0) waitpid(p, NULL, 0);
}
void papercut_reveal(const u8 *s, size_t n) {
    char *p = text(s, n), *slash = strrchr(p, '/'); if (slash && slash != p) *slash = 0;
    char *v[] = {"xdg-open", p, NULL}; detach(v); free(p);
}

void papercut_pause(uint32_t ms) { papercut_sleep(ms); }
// Only Windows has these.
void papercut_test_place(void) {}
void papercut_allow_page(void) {}
int papercut_guarded(void) { return 0; }
int papercut_allow_self(void) { return 2; }
int papercut_request(const u8 *s, size_t n) { (void)s; (void)n; return 2; }

// ---- updating ----
i64 papercut_env(const u8 *s, size_t n, u8 *out, size_t cap) { char *k = text(s, n); const char *v = getenv(k); free(k); size_t l = v ? strlen(v) : 0; if (l > cap) return 0; if (l) memcpy(out, v, l); return (i64)l; }

static int in_path(const char *name);
static pid_t fetcher; static char *fetch_file; static i64 fetch_state = -2;
// Downloads with what the desktop has: curl, wget or Python. All of them check the server's certificate.
int papercut_fetch(const u8 *u, size_t un, const u8 *f, size_t fn) {
    if (fetcher) return 0;
    char *url = text(u, un), *file = text(f, fn);
    char *c[] = {"curl", "-fsSL", "--retry", "2", "--connect-timeout", "15", "-A", "PaperCut", "-o", file, url, NULL};
    char *w[] = {"wget", "-q", "-T", "15", "-U", "PaperCut", "-O", file, url, NULL};
    char *y[] = {"python3", "-c", "import sys,shutil,urllib.request as r\nshutil.copyfileobj(r.urlopen(r.Request(sys.argv[2],headers={'User-Agent':'PaperCut'}),timeout=15),open(sys.argv[1],'wb'))", file, url, NULL};
    char **v = in_path("curl") ? c : in_path("wget") ? w : in_path("python3") ? y : NULL;
    unlink(file); pid_t me = getpid(), pid = v ? fork() : -1;
    if (!pid) {
        prctl(PR_SET_PDEATHSIG, SIGKILL); if (getppid() != me) _exit(127);
        int z = open("/dev/null", O_RDWR); dup2(z, 0); dup2(z, 1); execvp(v[0], v); _exit(127);
    }
    free(url); free(fetch_file); fetch_file = file; fetch_state = pid > 0 ? 0 : -2; fetcher = pid > 0 ? pid : 0;
    return pid > 0;
}
i64 papercut_fetched(void) {
    if (!fetcher) return fetch_state;
    int st; struct stat s; pid_t r = waitpid(fetcher, &st, WNOHANG);
    if (!r || (r < 0 && errno == EINTR)) return stat(fetch_file, &s) ? 0 : (i64)s.st_size;
    fetcher = 0; return fetch_state = r > 0 && WIFEXITED(st) && !WEXITSTATUS(st) ? -1 : -2;
}
// Puts `file` where this AppImage is, and starts it as soon as this program has ended.
int papercut_replace_self(const u8 *s, size_t n) {
    const char *app = getenv("APPIMAGE"); char *file = text(s, n), pid[24]; struct stat st; int ok = 0;
    if (app && *app == '/') { mode_t m = stat(app, &st) ? 0755 : (st.st_mode & 0777) | 0100; ok = !chmod(file, m) && !rename(file, app); }
    free(file); if (!ok) return 0;
    snprintf(pid, sizeof pid, "%d", (int)getpid());
    char *v[] = {"sh", "-c", "while kill -0 \"$1\" 2>/dev/null; do sleep 0.1; done; exec \"$2\"", "sh", pid, (char *)app, NULL};
    detach(v); return 1;
}

// ---- choosing files: the desktop's own dialog through its portal, or else zenity or kdialog ----
static char *answer; static atomic_int asking; static int ask_kind; static char ask_name[256];
static void add_path(char **res, size_t *n, const char *p, size_t len) {
    char *b = realloc(*res, *n + len + 2); if (!b) return;
    *res = b; if (*n) b[(*n)++] = '\n';
    memcpy(b + *n, p, len); *n += len; b[*n] = 0;
}
static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static void add_uri(char **res, size_t *n, const char *u) {
    if (strncmp(u, "file://", 7)) return;
    u = strchr(u + 7, '/'); if (!u) return;
    char *p = malloc(strlen(u) + 1), *o = p; if (!p) return;
    for (; *u; u++) if (*u == '%' && hex(u[1]) >= 0 && hex(u[2]) >= 0) { *o++ = (char)(hex(u[1]) * 16 + hex(u[2])); u += 2; } else *o++ = *u;
    add_path(res, n, p, (size_t)(o - p)); free(p);
}
// ---- files dropped on the window: the window library calls papercut_dropped with a list of addresses ----
static char *dropped; static size_t dropped_len;
void papercut_dropped(const char *uris, size_t n) {
    char *all = text((const u8 *)uris, n), *save = NULL;
    for (char *u = strtok_r(all, "\r\n", &save); u; u = strtok_r(NULL, "\r\n", &save)) add_uri(&dropped, &dropped_len, u);
    free(all);
}
int papercut_drop_on(void) { return 1; }
i64 papercut_drop_size(void) { return (i64)dropped_len; }
void papercut_drop_take(u8 *out, size_t cap) { if (dropped && dropped_len <= cap) memcpy(out, dropped, dropped_len); free(dropped); dropped = NULL; dropped_len = 0; }

static void option(DBusMessageIter *opts, const char *key, int type, const void *value) {
    DBusMessageIter e, v; char sig[2] = {(char)type, 0};
    dbus_message_iter_open_container(opts, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, sig, &v);
    dbus_message_iter_append_basic(&v, type, value);
    dbus_message_iter_close_container(&e, &v); dbus_message_iter_close_container(opts, &e);
}
// 1 when the portal answered (`res` stays NULL if that was "cancel"), 0 when there is no portal.
static int ask_portal(char **res, size_t *n) {
    static const char *titles[] = {"Import", "Open a project", "Save the project", "Export"};
    DBusError err; dbus_error_init(&err); int done = 0;
    DBusConnection *c = dbus_bus_get_private(DBUS_BUS_SESSION, &err);
    if (!c) { dbus_error_free(&err); return 0; }
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    dbus_bus_add_match(c, "type='signal',interface='org.freedesktop.portal.Request',member='Response'", &err);
    DBusMessage *m = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.FileChooser", ask_kind >= 2 ? "SaveFile" : "OpenFile"), *r = NULL;
    const char *parent = "", *title = titles[ask_kind], *name = ask_name; dbus_bool_t yes = TRUE; DBusMessageIter i, o;
    dbus_message_iter_init_append(m, &i);
    dbus_message_iter_append_basic(&i, DBUS_TYPE_STRING, &parent); dbus_message_iter_append_basic(&i, DBUS_TYPE_STRING, &title);
    dbus_message_iter_open_container(&i, DBUS_TYPE_ARRAY, "{sv}", &o);
    if (ask_kind == 0) option(&o, "multiple", DBUS_TYPE_BOOLEAN, &yes);
    if (ask_kind >= 2) option(&o, "current_name", DBUS_TYPE_STRING, &name);
    dbus_message_iter_close_container(&i, &o);
    if (!dbus_error_is_set(&err)) r = dbus_connection_send_with_reply_and_block(c, m, 10000, &err);
    dbus_message_unref(m);
    const char *handle = NULL;
    if (r && dbus_message_get_args(r, &err, DBUS_TYPE_OBJECT_PATH, &handle, DBUS_TYPE_INVALID)) {
        done = 1; int waiting = 1;
        while (waiting && dbus_connection_read_write(c, 200)) for (DBusMessage *s; (s = dbus_connection_pop_message(c)); dbus_message_unref(s)) {
            uint32_t code = 2; DBusMessageIter a, d, e, v, u;
            if (!dbus_message_is_signal(s, "org.freedesktop.portal.Request", "Response") || !dbus_message_has_path(s, handle) || !dbus_message_iter_init(s, &a)) continue;
            waiting = 0;
            if (dbus_message_iter_get_arg_type(&a) != DBUS_TYPE_UINT32) continue;
            dbus_message_iter_get_basic(&a, &code);
            if (code || !dbus_message_iter_next(&a) || dbus_message_iter_get_arg_type(&a) != DBUS_TYPE_ARRAY) continue;
            for (dbus_message_iter_recurse(&a, &d); dbus_message_iter_get_arg_type(&d) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&d)) {
                const char *key; dbus_message_iter_recurse(&d, &e); dbus_message_iter_get_basic(&e, &key); dbus_message_iter_next(&e);
                if (strcmp(key, "uris")) continue;
                dbus_message_iter_recurse(&e, &v); if (dbus_message_iter_get_arg_type(&v) != DBUS_TYPE_ARRAY) continue;
                for (dbus_message_iter_recurse(&v, &u); dbus_message_iter_get_arg_type(&u) == DBUS_TYPE_STRING; dbus_message_iter_next(&u)) { const char *x; dbus_message_iter_get_basic(&u, &x); add_uri(res, n, x); }
            }
        }
    }
    if (r) dbus_message_unref(r);
    dbus_error_free(&err); dbus_connection_close(c); dbus_connection_unref(c);
    return done;
}
static int in_path(const char *name) {
    const char *p = getenv("PATH"); char f[PATH_MAX];
    while (p && *p) { size_t k = strcspn(p, ":"); snprintf(f, sizeof f, "%.*s/%s", (int)k, p, name); if (!access(f, X_OK)) return 1; p += k; p += *p == ':'; }
    return 0;
}
static void ask_helper(char **res, size_t *n) {
    char *z[8] = {"zenity", "--file-selection", NULL}, *k[8] = {"kdialog", NULL}, **v = NULL; char file[300]; int zi = 2, ki = 1, fd[2];
    snprintf(file, sizeof file, "--filename=%s", ask_name);
    if (ask_kind == 0) { z[zi++] = "--multiple"; z[zi++] = "--separator=\n"; k[ki++] = "--multiple"; k[ki++] = "--separate-output"; }
    if (ask_kind >= 2) { z[zi++] = "--save"; z[zi++] = file; k[ki++] = "--getsavefilename"; k[ki++] = ask_name; } else k[ki++] = "--getopenfilename";
    v = in_path("zenity") ? z : in_path("kdialog") ? k : NULL;
    if (!v || pipe2(fd, O_CLOEXEC)) return;
    pid_t p = fork();
    if (!p) { dup2(fd[1], 1); execvp(v[0], v); _exit(127); }
    close(fd[1]); char buf[4096]; ssize_t g; char *all = NULL; size_t len = 0;
    while (p > 0 && ((g = read(fd[0], buf, sizeof buf)) > 0 || (g < 0 && errno == EINTR))) if (g > 0) { char *b = realloc(all, len + (size_t)g + 1); if (!b) break; all = b; memcpy(all + len, buf, (size_t)g); len += (size_t)g; }
    close(fd[0]); int st = 1; if (p > 0) waitpid(p, &st, 0);
    while (len && all[len - 1] == '\n') len--;
    if (len && !st) add_path(res, n, all, len);
    free(all);
}
static void *ask(void *unused) {
    (void)unused; char *res = NULL; size_t n = 0;
    if (!ask_portal(&res, &n)) ask_helper(&res, &n);
    answer = res; asking = 2; return NULL;
}
int papercut_ask(int kind, const u8 *name, size_t nn) {
    int idle = 0; if (kind < 0 || kind > 3 || !atomic_compare_exchange_strong(&asking, &idle, 1)) return 0;
    static int once; if (!once) { once = 1; dbus_threads_init_default(); }
    snprintf(ask_name, sizeof ask_name, "%.*s%s", (int)nn, (const char *)name, kind == 3 ? ".mp4" : ""); ask_kind = kind;
    pthread_t t; if (pthread_create(&t, NULL, ask, NULL)) { asking = 0; return 0; }
    pthread_detach(t); return 1;
}
i64 papercut_answer(u8 *out, size_t cap) {
    if (asking != 2) return asking ? -1 : 0;
    size_t n = answer ? strlen(answer) : 0; if (n > cap) n = 0;
    if (n) memcpy(out, answer, n);
    free(answer); answer = NULL; asking = 0; return (i64)n;
}

// ---- where things are ----
static i64 give(const char *s, u8 *out, size_t cap) { size_t n = strlen(s); if (n > cap) return 0; memcpy(out, s, n); return (i64)n; }
// 0: the folder for settings and converted media, made if needed. 1: the folder of this program.
i64 papercut_where(int what, u8 *out, size_t cap) {
    char p[PATH_MAX];
    if (what == 1) { ssize_t n = readlink("/proc/self/exe", p, sizeof p - 1); if (n <= 0) return 0; p[n] = 0; char *s = strrchr(p, '/'); if (s) s[1] = 0; return give(p, out, cap); }
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (x && *x == '/') snprintf(p, sizeof p, "%s", x); else { snprintf(p, sizeof p, "%s/.local", h ? h : "/tmp"); mkdir(p, 0700); snprintf(p, sizeof p, "%s/.local/share", h ? h : "/tmp"); }
    mkdir(p, 0700); strncat(p, "/papercut/", sizeof p - strlen(p) - 1); mkdir(p, 0700);
    return give(p, out, cap);
}
// Whether this is the only copy with a window. The lock goes away with the program.
int papercut_only(void) {
    u8 p[PATH_MAX]; i64 n = papercut_where(0, p, sizeof p - 8); memcpy(p + n, "lock", 5);
    int fd = open((char *)p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    return fd < 0 || !flock(fd, LOCK_EX | LOCK_NB);
}
void papercut_say(const u8 *s, size_t n) { fprintf(stderr, "%.*s\n", (int)n, (const char *)s); }
