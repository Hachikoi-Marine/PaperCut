// A mouse for the Wayland test, which has none: reads "move X Y", "down" and "up", and answers "ok".
// cc linux/pointer.c -o pointer -lwayland-client. For a 1920 by 1080 screen on sway.
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <wayland-client.h>

static const struct wl_interface pointer_i;
static const struct wl_interface *none[8], *make[] = {&wl_seat_interface, &pointer_i};
static const struct wl_message pointer_r[] = {{"motion", "uff", none}, {"motion_absolute", "uuuuu", none}, {"button", "uuu", none}, {"axis", "uuf", none}, {"frame", "", none}, {"axis_source", "u", none}, {"axis_stop", "uu", none}, {"axis_discrete", "uufi", none}, {"destroy", "", none}};
static const struct wl_interface pointer_i = {"zwlr_virtual_pointer_v1", 1, 9, pointer_r, 0, NULL};
static const struct wl_message manager_r[] = {{"create_virtual_pointer", "?on", make}, {"destroy", "", none}};
static const struct wl_interface manager_i = {"zwlr_virtual_pointer_manager_v1", 1, 2, manager_r, 0, NULL};
static struct wl_proxy *manager; static struct wl_seat *seat;

static void found(void *d, struct wl_registry *r, uint32_t name, const char *i, uint32_t v) {
    (void)d; (void)v;
    if (!strcmp(i, manager_i.name)) manager = wl_registry_bind(r, name, &manager_i, 1);
    if (!strcmp(i, "wl_seat")) seat = wl_registry_bind(r, name, &wl_seat_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) { (void)d; (void)r; (void)n; }
static uint32_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }

int main(void) {
    static const struct wl_registry_listener l = {found, gone};
    struct wl_display *d = wl_display_connect(NULL); if (!d) return 1;
    wl_registry_add_listener(wl_display_get_registry(d), &l, NULL); wl_display_roundtrip(d);
    if (!manager || !seat) return 2;
    struct wl_proxy *p = wl_proxy_marshal_constructor(manager, 0, &pointer_i, seat, NULL);
    wl_display_roundtrip(d); puts("ok"); fflush(stdout);
    for (char line[64]; fgets(line, sizeof line, stdin);) {
        unsigned x, y;
        if (sscanf(line, "move %u %u", &x, &y) == 2) wl_proxy_marshal(p, 1, now(), x, y, 1920u, 1080u);
        else wl_proxy_marshal(p, 2, now(), 0x110u, line[0] == 'd' ? 1u : 0u);
        wl_proxy_marshal(p, 4); if (wl_display_roundtrip(d) < 0) return 3;
        puts("ok"); fflush(stdout);
    }
}
