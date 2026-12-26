// Fetches a web address into a file on a thread of its own. urlmon is loaded only when needed.
#define COBJMACROS
#include <windows.h>
#include <urlmon.h>
#include <stdint.h>
#include <stdlib.h>

typedef HRESULT(WINAPI *Fetch)(void *, LPCWSTR, LPCWSTR, DWORD, void *);
static wchar_t *from, *into;
static volatile LONG64 state = -2; // bytes so far, -1 done, -2 failed

static HRESULT WINAPI query(IBindStatusCallback *t, REFIID id, void **o) { if (IsEqualIID(id, &IID_IUnknown) || IsEqualIID(id, &IID_IBindStatusCallback)) { *o = t; return S_OK; } *o = NULL; return E_NOINTERFACE; }
static ULONG WINAPI add(IBindStatusCallback *t) { (void)t; return 2; }
static ULONG WINAPI release(IBindStatusCallback *t) { (void)t; return 1; }
static HRESULT WINAPI start(IBindStatusCallback *t, DWORD r, IBinding *b) { (void)t; (void)r; (void)b; return S_OK; }
static HRESULT WINAPI priority(IBindStatusCallback *t, LONG *p) { (void)t; (void)p; return E_NOTIMPL; }
static HRESULT WINAPI low(IBindStatusCallback *t, DWORD r) { (void)t; (void)r; return S_OK; }
static HRESULT WINAPI progress(IBindStatusCallback *t, ULONG n, ULONG max, ULONG code, LPCWSTR s) { (void)t; (void)max; (void)code; (void)s; InterlockedExchange64(&state, n); return S_OK; }
static HRESULT WINAPI stop(IBindStatusCallback *t, HRESULT r, LPCWSTR s) { (void)t; (void)r; (void)s; return S_OK; }
static HRESULT WINAPI info(IBindStatusCallback *t, DWORD *f, BINDINFO *b) { (void)t; (void)b; *f = BINDF_GETNEWESTVERSION | BINDF_NOWRITECACHE; return S_OK; }
static HRESULT WINAPI data(IBindStatusCallback *t, DWORD a, DWORD b, FORMATETC *c, STGMEDIUM *d) { (void)t; (void)a; (void)b; (void)c; (void)d; return S_OK; }
static HRESULT WINAPI object(IBindStatusCallback *t, REFIID i, IUnknown *u) { (void)t; (void)i; (void)u; return S_OK; }

static DWORD WINAPI run(void *unused) {
    (void)unused; static IBindStatusCallbackVtbl table = {query, add, release, start, priority, low, progress, stop, info, data, object}; static IBindStatusCallback cb = {&table};
    HRESULT init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    HMODULE lib = LoadLibraryExW(L"urlmon.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    Fetch fetch = lib ? (Fetch)(void *)GetProcAddress(lib, "URLDownloadToFileW") : NULL;
    int ok = fetch && fetch(NULL, from, into, 0, &cb) == S_OK && GetFileAttributesW(into) != INVALID_FILE_ATTRIBUTES;
    if (SUCCEEDED(init)) CoUninitialize();
    free(from); free(into); from = into = NULL; InterlockedExchange64(&state, ok ? -1 : -2);
    return 0;
}
static wchar_t *copy(const uint8_t *s, size_t n) { wchar_t *w = calloc(n + 1, 2); if (w && n) MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)n, w, (int)n); return w; }
// Starts fetching, one file at a time. 0 when it can't.
int papercut_fetch(const uint8_t *u, size_t un, const uint8_t *f, size_t fn) {
    if (state >= 0) return 0;
    from = copy(u, un); into = copy(f, fn); if (!from || !into) return 0;
    DeleteFileW(into); state = 0; HANDLE t = CreateThread(NULL, 0, run, NULL, 0, NULL);
    if (!t) { state = -2; return 0; }
    CloseHandle(t); return 1;
}
int64_t papercut_fetched(void) { return state; }
