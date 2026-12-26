// The Windows side of host.h, and the few things the app itself needs from Windows.
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <compressapi.h>
#include "host.h"

static wchar_t *wide_of(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0); wchar_t *w = malloc((size_t)(n > 0 ? n : 1) * 2);
    if (w) { w[0] = 0; MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n); }
    return w;
}
static wchar_t *wide_n(const u8 *s, size_t n) { char *t = text(s, n); wchar_t *w = t ? wide_of(t) : NULL; free(t); return w; }

// ---- files ----
const u8 *host_map(const char *path, size_t *len) {
    wchar_t *w = wide_of(path); LARGE_INTEGER size = {0}; const u8 *p = NULL;
    HANDLE f = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL); free(w);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0) {
        HANDLE m = CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL);
        if (m) { p = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0); CloseHandle(m); }
    }
    CloseHandle(f); *len = (size_t)size.QuadPart;
    return p;
}
void host_unmap(const u8 *p, size_t len) { (void)len; UnmapViewOfFile(p); }
FILE *host_open(const char *path, const char *mode) { wchar_t *w = wide_of(path), *m = wide_of(mode); FILE *f = _wfopen(w, m); free(w); free(m); return f; }

// Size of a file, or -1. `when` gives the time it was changed instead.
i64 papercut_stat(const u8 *s, size_t n, int when) {
    wchar_t *w = wide_n(s, n); WIN32_FILE_ATTRIBUTE_DATA d; BOOL ok = GetFileAttributesExW(w, GetFileExInfoStandard, &d); free(w);
    if (!ok) return -1;
    return when ? (i64)(((uint64_t)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime) >> 1) : (i64)((uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow);
}
int papercut_rename(const u8 *a, size_t an, const u8 *b, size_t bn) { wchar_t *x = wide_n(a, an), *y = wide_n(b, bn); int ok = MoveFileExW(x, y, MOVEFILE_REPLACE_EXISTING); free(x); free(y); return ok; }
int papercut_delete(const u8 *s, size_t n) { wchar_t *w = wide_n(s, n); int ok = DeleteFileW(w); free(w); return ok; }
int papercut_remove_dir(const u8 *s, size_t n) { wchar_t *w = wide_n(s, n); int ok = RemoveDirectoryW(w); free(w); return ok; }
void papercut_pause(uint32_t ms) { Sleep(ms); }
void papercut_allow_page(void) { ShellExecuteW(NULL, NULL, L"windowsdefender://allowappthroughfolder/", NULL, NULL, SW_SHOWNORMAL); }
// Opens the folder a file is in, with the file selected.
void papercut_reveal(const u8 *s, size_t n) {
    wchar_t *w = wide_n(s, n); for (wchar_t *c = w; *c; c++) if (*c == '/') *c = '\\';
    PIDLIST_ABSOLUTE id = ILCreateFromPathW(w); if (id) { SHOpenFolderAndSelectItems(id, 0, NULL, 0); ILFree(id); }
    free(w);
}

// ---- pictures ----
int host_jpeg(const u8 *data, size_t len, u8 *out, size_t cap, int *w, int *h) {
    static IWICImagingFactory *wic;
    if (!wic) { CoInitializeEx(NULL, COINIT_APARTMENTTHREADED); if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&wic))) return 0; }
    IWICStream *st = NULL; IWICBitmapDecoder *d = NULL; IWICBitmapFrameDecode *f = NULL; IWICFormatConverter *c = NULL; UINT x = 0, y = 0;
    HRESULT r = IWICImagingFactory_CreateStream(wic, &st);
    if (SUCCEEDED(r)) r = IWICStream_InitializeFromMemory(st, (BYTE *)data, (DWORD)len);
    if (SUCCEEDED(r)) r = IWICImagingFactory_CreateDecoderFromStream(wic, (IStream *)st, NULL, WICDecodeMetadataCacheOnDemand, &d);
    if (SUCCEEDED(r)) r = IWICBitmapDecoder_GetFrame(d, 0, &f);
    if (SUCCEEDED(r)) r = IWICImagingFactory_CreateFormatConverter(wic, &c);
    if (SUCCEEDED(r)) r = IWICFormatConverter_Initialize(c, (IWICBitmapSource *)f, &GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(r)) r = IWICFormatConverter_GetSize(c, &x, &y);
    if (SUCCEEDED(r) && (size_t)x * y * 4 > cap) r = E_FAIL;
    if (SUCCEEDED(r)) r = IWICFormatConverter_CopyPixels(c, NULL, x * 4, x * y * 4, out);
    if (c) IWICFormatConverter_Release(c);
    if (f) IWICBitmapFrameDecode_Release(f);
    if (d) IWICBitmapDecoder_Release(d);
    if (st) IWICStream_Release(st);
    *w = (int)x; *h = (int)y;
    return SUCCEEDED(r);
}

// ---- time and sound ----
static SRWLOCK lock = SRWLOCK_INIT;
void host_lock(void) { AcquireSRWLockExclusive(&lock); }
void host_unlock(void) { ReleaseSRWLockExclusive(&lock); }
double host_seconds(void) { LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return (double)t.QuadPart / (double)f.QuadPart; }

#define BUFS 4
#define BUF_N 1024
static HWAVEOUT dev; static HANDLE ready, player; static volatile LONG stopping;
static DWORD WINAPI feed(void *unused) {
    (void)unused; static int16_t pcm[BUFS][BUF_N * 2]; WAVEHDR h[BUFS] = {0};
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    for (int i = 0; i < BUFS; i++) { h[i].lpData = (LPSTR)pcm[i]; h[i].dwBufferLength = sizeof pcm[i]; waveOutPrepareHeader(dev, &h[i], sizeof h[i]); h[i].dwFlags |= WHDR_DONE; }
    while (!stopping) {
        for (int i = 0; i < BUFS && !stopping; i++) if (h[i].dwFlags & WHDR_DONE) { mix_next(pcm[i], BUF_N); h[i].dwFlags &= ~(DWORD)WHDR_DONE; waveOutWrite(dev, &h[i], sizeof h[i]); }
        WaitForSingleObject(ready, 50);
    }
    waveOutReset(dev);
    for (int i = 0; i < BUFS; i++) waveOutUnprepareHeader(dev, &h[i], sizeof h[i]);
    return 0;
}
void host_audio_start(void) {
    WAVEFORMATEX f = {WAVE_FORMAT_PCM, 2, RATE, RATE * 4, 4, 16, 0};
    if (!ready) ready = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (waveOutOpen(&dev, WAVE_MAPPER, &f, (DWORD_PTR)ready, 0, CALLBACK_EVENT)) { dev = NULL; return; }
    stopping = 0; player = CreateThread(NULL, 0, feed, NULL, 0, NULL);
}
void host_audio_stop(void) {
    if (!dev) return;
    stopping = 1; SetEvent(ready);
    if (player) { WaitForSingleObject(player, INFINITE); CloseHandle(player); player = NULL; }
    waveOutClose(dev); dev = NULL;
}
i64 host_audio_played(void) { MMTIME t = {.wType = TIME_SAMPLES}; return dev && !waveOutGetPosition(dev, &t, sizeof t) && t.wType == TIME_SAMPLES ? (i64)t.u.sample : -1; }

// ---- other programs ----
#define JOBS 16
static HANDLE jobs[JOBS], group;
// Moves of finished files run on threads; the rest of the jobs are programs.
typedef struct { wchar_t *from, *part, *to; volatile LONG stop; } Move;
static Move *moves[JOBS];

// Quotes one argument the way Windows programs take them apart again.
static wchar_t *quote(wchar_t *o, const wchar_t *a) {
    *o++ = '"';
    for (;; a++) {
        int n = 0; while (*a == '\\') { a++; n++; }
        if (!*a) { while (n--) { *o++ = '\\'; *o++ = '\\'; } break; }
        if (*a == '"') { while (n--) { *o++ = '\\'; *o++ = '\\'; } *o++ = '\\'; *o++ = '"'; }
        else { while (n--) *o++ = '\\'; *o++ = *a; }
    }
    *o++ = '"'; return o;
}
// Starts a program without a window. `args` are separated by \x1f. What it says goes to `log`.
int papercut_run(const u8 *args, size_t an, const u8 *cwd, size_t cn, const u8 *log, size_t ln) {
    int slot = 0; while (slot < JOBS && jobs[slot]) slot++;
    if (slot == JOBS) return -1;
    wchar_t *all = wide_n(args, an), *dir = wide_n(cwd, cn), *lp = wide_n(log, ln), *line = malloc((wcslen(all) * 2 + an * 2 + 8) * 2), *o = line;
    for (wchar_t *p = all; p;) { wchar_t *e = wcschr(p, 0x1f); if (e) *e = 0; if (o != line) *o++ = ' '; o = quote(o, p); p = e ? e + 1 : NULL; }
    *o = 0;
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE}; STARTUPINFOW si = {.cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES}; PROCESS_INFORMATION pi = {0};
    HANDLE out = CreateFileW(lp, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, NULL), in = CreateFileW(L"NUL", GENERIC_READ, 0, &sa, OPEN_EXISTING, 0, NULL);
    si.hStdOutput = si.hStdError = out; si.hStdInput = in;
    BOOL ok = o - line < 32767 && CreateProcessW(NULL, line, NULL, NULL, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | CREATE_SUSPENDED, NULL, dir, &si, &pi);
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
    free(all); free(dir); free(lp); free(line);
    if (!ok) return -1;
    // Everything started here ends with the app.
    if (!group && (group = CreateJobObjectW(NULL, NULL))) { JOBOBJECT_EXTENDED_LIMIT_INFORMATION j = {0}; j.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; SetInformationJobObject(group, JobObjectExtendedLimitInformation, &j, sizeof j); }
    if (group) AssignProcessToJobObject(group, pi.hProcess);
    ResumeThread(pi.hThread); CloseHandle(pi.hThread); jobs[slot] = pi.hProcess;
    return slot;
}
static void end_move(int j) { Move *m = moves[j]; moves[j] = NULL; free(m->from); free(m->part); free(m->to); free(m); }
static DWORD CALLBACK moving(LARGE_INTEGER a, LARGE_INTEGER b, LARGE_INTEGER c, LARGE_INTEGER d, DWORD e, DWORD f, HANDLE g, HANDLE h, void *m) {
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; return ((Move *)m)->stop ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}
static DWORD WINAPI move(void *p) {
    Move *m = p;
    return !(MoveFileWithProgressW(m->from, m->part, moving, m, MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING) && !m->stop && MoveFileExW(m->part, m->to, MOVEFILE_REPLACE_EXISTING));
}
int papercut_place(const u8 *a, size_t an, const u8 *p, size_t pn, const u8 *b, size_t bn) {
    int slot = 0; while (slot < JOBS && jobs[slot]) slot++;
    Move *m = slot < JOBS ? calloc(1, sizeof *m) : NULL; if (!m) return -1;
    m->from = wide_n(a, an); m->part = wide_n(p, pn); m->to = wide_n(b, bn); moves[slot] = m;
    if (!(jobs[slot] = CreateThread(NULL, 0, move, m, 0, NULL))) { end_move(slot); return -1; }
    return slot;
}
// Tries with a file of its own next to `path`, which is gone again at once.
int papercut_can_write(const u8 *s, size_t n) {
    wchar_t *w = wide_n(s, n), *t = malloc((wcslen(w) + 40) * 2); swprintf(t, wcslen(w) + 40, L"%ls.%lu.try", w, GetCurrentProcessId());
    HANDLE h = CreateFileW(t, GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, NULL); DWORD e = GetLastError(); int r = 1;
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    else {
        // "No such file" from a folder that is there is how the ransomware protection answers.
        wchar_t *q = wcsrchr(t, '/'), *z = wcsrchr(t, '\\'); if (!q || (z && z > q)) q = z;
        if (q) q[1] = 0;
        r = e == ERROR_FILE_NOT_FOUND && q && GetFileAttributesW(t) != INVALID_FILE_ATTRIBUTES ? 2 : 0;
    }
    free(w); free(t); return r;
}
// -1 while it runs, then its exit code, once.
int papercut_poll(int j) {
    if (j < 0 || j >= JOBS || !jobs[j]) return 1;
    if (WaitForSingleObject(jobs[j], 0) == WAIT_TIMEOUT) return -1;
    DWORD code = 1; if (moves[j]) { GetExitCodeThread(jobs[j], &code); end_move(j); } else GetExitCodeProcess(jobs[j], &code);
    CloseHandle(jobs[j]); jobs[j] = NULL;
    return code ? 1 : 0;
}
void papercut_kill(int j) { if (j >= 0 && j < JOBS && jobs[j]) { if (moves[j]) { moves[j]->stop = 1; WaitForSingleObject(jobs[j], INFINITE); end_move(j); } else { TerminateProcess(jobs[j], 1); WaitForSingleObject(jobs[j], 3000); } CloseHandle(jobs[j]); jobs[j] = NULL; } }

// ---- choosing files, on a thread of its own so that the window keeps working ----
HWND host_own_window(void); void papercut_test_place(void);
static char *answer; static volatile LONG asking; static int ask_kind; static wchar_t ask_name[260]; static HWND owner;
static DWORD WINAPI ask(void *unused) {
    (void)unused; char *res = NULL; size_t n = 0; IFileDialog *d = NULL; IShellItemArray *many = NULL; int save = ask_kind >= 2;
    static const COMDLG_FILTERSPEC types[4][3] = {
        {{L"Video, sound and pictures", L"*.mp4;*.mov;*.mkv;*.webm;*.avi;*.wmv;*.flv;*.m4v;*.mpg;*.mpeg;*.ts;*.mts;*.m2ts;*.3gp;*.ogv;*.vob;*.mxf;*.gif;*.mp3;*.wav;*.flac;*.m4a;*.aac;*.ogg;*.opus;*.wma;*.png;*.jpg;*.jpeg;*.bmp"}, {L"All files", L"*.*"}},
        {{L"Paper Cut project", L"*.papercut"}, {L"All files", L"*.*"}}, {{L"Paper Cut project", L"*.papercut"}, {L"All files", L"*.*"}}, {{L"MP4 video", L"*.mp4"}, {L"MP3, sound only", L"*.mp3"}, {L"WAV, sound only", L"*.wav"}}};
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED); papercut_test_place();
    HRESULT r = CoCreateInstance(save ? &CLSID_FileSaveDialog : &CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, save ? &IID_IFileSaveDialog : &IID_IFileOpenDialog, (void **)&d);
    if (SUCCEEDED(r)) {
        IFileDialog_SetFileTypes(d, ask_kind == 3 ? 3 : 2, types[ask_kind]);
        // Without FOS_NOTESTFILECREATE, Windows says that a file "wasn't found" when it blocks a folder. The app explains it better.
        if (save) { IFileDialog_SetFileName(d, ask_name); IFileDialog_SetDefaultExtension(d, ask_kind == 3 ? L"mp4" : L"papercut"); }
        DWORD o = 0; IFileDialog_GetOptions(d, &o); IFileDialog_SetOptions(d, o | FOS_FORCEFILESYSTEM | (save ? FOS_NOTESTFILECREATE : 0) | (ask_kind == 0 ? FOS_ALLOWMULTISELECT : 0));
        r = IFileDialog_Show(d, owner);
    }
    if (SUCCEEDED(r)) {
        DWORD count = 1; if (!save) { r = IFileOpenDialog_GetResults((IFileOpenDialog *)d, &many); if (SUCCEEDED(r)) IShellItemArray_GetCount(many, &count); }
        for (DWORD i = 0; SUCCEEDED(r) && i < count; i++) {
            IShellItem *it = NULL; LPWSTR p = NULL;
            if (save) IFileDialog_GetResult(d, &it); else IShellItemArray_GetItemAt(many, i, &it);
            if (it && SUCCEEDED(IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &p))) {
                int k = WideCharToMultiByte(CP_UTF8, 0, p, -1, NULL, 0, NULL, NULL); char *b = realloc(res, n + (size_t)k + 1);
                if (b) { res = b; if (n) res[n++] = '\n'; WideCharToMultiByte(CP_UTF8, 0, p, -1, res + n, k, NULL, NULL); n += (size_t)k - 1; }
                CoTaskMemFree(p);
            }
            if (it) IShellItem_Release(it);
        }
    }
    if (many) IShellItemArray_Release(many);
    if (d) IFileDialog_Release(d);
    CoUninitialize(); answer = res; InterlockedExchange(&asking, 2);
    return 0;
}
// 0 import, 1 open a project, 2 save a project, 3 export.
int papercut_ask(int kind, const u8 *name, size_t nn) {
    if (kind < 0 || kind > 3 || InterlockedCompareExchange(&asking, 1, 0)) return 0;
    wchar_t *w = wide_n(name, nn); wcsncpy(ask_name, w, 259); free(w); ask_kind = kind; owner = host_own_window();
    HANDLE t = CreateThread(NULL, 0, ask, NULL, 0, NULL); if (!t) { asking = 0; return 0; }
    CloseHandle(t); return 1;
}
// -1 while the dialog is open, 0 if it was cancelled, or the length of the paths, one on each line.
i64 papercut_answer(u8 *out, size_t cap) {
    if (asking != 2) return asking ? -1 : 0;
    size_t n = answer ? strlen(answer) : 0; if (n > cap) n = 0;
    if (n) memcpy(out, answer, n);
    free(answer); answer = NULL; InterlockedExchange(&asking, 0);
    return (i64)n;
}

// ---- ffmpeg, packed inside this program ----
// Writes it to `path` unless it is there already. The packed copy starts with its real size.
int papercut_unpack(const u8 *s, size_t n) {
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(3), (LPCWSTR)RT_RCDATA); wchar_t *path = wide_n(s, n); int ok = 0;
    WIN32_FILE_ATTRIBUTE_DATA d; BOOL there = GetFileAttributesExW(path, GetFileExInfoStandard, &d);
    if (!r) { free(path); return there; }
    const u8 *p = LockResource(LoadResource(NULL, r)); size_t len = SizeofResource(NULL, r) - 8; uint64_t size; memcpy(&size, p, 8);
    if (there && ((uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow) == size) { free(path); return 1; }
    DECOMPRESSOR_HANDLE h = NULL; SIZE_T got = 0; u8 *buf = malloc(size); wchar_t part[MAX_PATH + 8]; swprintf(part, MAX_PATH + 8, L"%ls.part", path);
    if (buf && CreateDecompressor(COMPRESS_ALGORITHM_LZMS, NULL, &h) && Decompress(h, p + 8, len, buf, size, &got) && got == size) {
        FILE *f = _wfopen(part, L"wb");
        if (f) { ok = fwrite(buf, 1, size, f) == size; ok = !fclose(f) && ok; ok = ok && MoveFileExW(part, path, MOVEFILE_REPLACE_EXISTING); if (!ok) DeleteFileW(part); }
    }
    if (h) CloseDecompressor(h);
    free(buf); free(path);
    return ok;
}
