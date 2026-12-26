// Files dropped on the window, and where test windows open. Blood's window library has neither.
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static char *dropped; static size_t dropped_len;

static LRESULT CALLBACK watch(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR d) {
    (void)d;
    if (m == WM_DROPFILES) {
        HDROP f = (HDROP)w; UINT n = DragQueryFileW(f, 0xFFFFFFFF, NULL, 0);
        for (UINT i = 0; i < n; i++) {
            UINT k = DragQueryFileW(f, i, NULL, 0) + 1; wchar_t *p = malloc(k * 2); if (!p) break;
            DragQueryFileW(f, i, p, k); int u = WideCharToMultiByte(CP_UTF8, 0, p, -1, NULL, 0, NULL, NULL); char *b = realloc(dropped, dropped_len + (size_t)u + 1);
            if (b) { dropped = b; if (dropped_len) b[dropped_len++] = '\n'; WideCharToMultiByte(CP_UTF8, 0, p, -1, b + dropped_len, u, NULL, NULL); dropped_len += (size_t)u - 1; }
            free(p);
        }
        DragFinish(f); return 0;
    }
    if (m == WM_NCDESTROY) RemoveWindowSubclass(h, watch, id);
    return DefSubclassProc(h, m, w, l);
}
static BOOL CALLBACK first(HWND h, LPARAM out) { if (IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) { *(HWND *)out = h; return FALSE; } return TRUE; }
// The window of the thread that calls, also while another program is in front.
HWND host_own_window(void) { HWND h = GetActiveWindow(); if (!h) EnumThreadWindows(GetCurrentThreadId(), first, (LPARAM)&h); return h; }

// Lets files be dropped on the window. 0 while there is no window yet.
int papercut_drop_on(void) {
    HWND h = host_own_window(); if (!h || !SetWindowSubclass(h, watch, 1, 0)) return 0;
    DragAcceptFiles(h, TRUE); return 1;
}
// How many bytes of paths were dropped, one path on each line, and then the paths themselves.
int64_t papercut_drop_size(void) { return (int64_t)dropped_len; }
void papercut_drop_take(uint8_t *out, size_t cap) {
    if (dropped_len <= cap && dropped) memcpy(out, dropped, dropped_len);
    free(dropped); dropped = NULL; dropped_len = 0;
}

// Tests say where windows open ("2560,40"), so that they stay out of the way and don't take the focus.
static int at_x, at_y;
static LRESULT CALLBACK place(int code, WPARAM w, LPARAM l) {
    if (code == HCBT_CREATEWND) { CREATESTRUCTW *c = ((CBT_CREATEWNDW *)l)->lpcs; if (!c->hwndParent && !(c->style & WS_CHILD)) { c->x = at_x; c->y = at_y; } }
    if (code == HCBT_ACTIVATE) return 1;
    return CallNextHookEx(NULL, code, w, l);
}
void papercut_test_place(void) {
    wchar_t t[64], *c; if (!GetEnvironmentVariableW(L"PAPERCUT_TEST", t, 64) || !GetEnvironmentVariableW(L"PAPERCUT_TEST_AT", t, 64) || !(c = wcschr(t, ','))) return;
    at_x = _wtoi(t); at_y = _wtoi(c + 1); SetWindowsHookExW(WH_CBT, place, NULL, GetCurrentThreadId());
}
