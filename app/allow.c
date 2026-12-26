// The ransomware protection of Windows (Controlled Folder Access): whether it is on, and letting this
// program through it. Only an administrator can change that, so Windows asks the person first.
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <stdint.h>
#include <stdlib.h>
#include <wbemidl.h>

static IWbemServices *defender(void) {
    IWbemLocator *l = NULL; IWbemServices *s = NULL; BSTR ns = SysAllocString(L"root\\Microsoft\\Windows\\Defender");
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(CoCreateInstance(&CLSID_WbemLocator, NULL, CLSCTX_INPROC_SERVER, &IID_IWbemLocator, (void **)&l))) {
        if (SUCCEEDED(IWbemLocator_ConnectServer(l, ns, NULL, NULL, NULL, WBEM_FLAG_CONNECT_USE_MAX_WAIT, NULL, NULL, &s)))
            CoSetProxyBlanket((IUnknown *)s, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL, RPC_C_AUTHN_LEVEL_PKT_PRIVACY, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
        IWbemLocator_Release(l);
    }
    SysFreeString(ns); return s;
}

// 1 when programs that Windows doesn't know are kept out of Documents, Downloads and so on.
int papercut_guarded(void) {
    IWbemServices *s = defender(); IEnumWbemClassObject *e = NULL; IWbemClassObject *o = NULL; ULONG got = 0; int on = 0;
    if (!s) return 0;
    BSTR wql = SysAllocString(L"WQL"), q = SysAllocString(L"SELECT EnableControlledFolderAccess FROM MSFT_MpPreference");
    if (SUCCEEDED(IWbemServices_ExecQuery(s, wql, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &e))) {
        CoSetProxyBlanket((IUnknown *)e, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL, RPC_C_AUTHN_LEVEL_PKT_PRIVACY, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
        if (IEnumWbemClassObject_Next(e, 5000, 1, &o, &got) == S_OK && got) {
            VARIANT v; VariantInit(&v);
            if (SUCCEEDED(IWbemClassObject_Get(o, L"EnableControlledFolderAccess", 0, &v, NULL, NULL))) on = (v.vt == VT_UI1 ? v.bVal : v.vt == VT_I4 ? v.lVal : 0) == 1;
            VariantClear(&v); IWbemClassObject_Release(o);
        }
        IEnumWbemClassObject_Release(e);
    }
    SysFreeString(wql); SysFreeString(q); IWbemServices_Release(s); return on;
}

// Adds this program, and nothing else, to the allowed ones. Works only as an administrator. 0 when done.
int papercut_allow_self(void) {
    IWbemServices *s = defender(); IWbemClassObject *c = NULL, *def = NULL, *in = NULL, *out = NULL; wchar_t me[32768];
    HRESULT r = E_FAIL; if (!s) return 2;
    DWORD n = GetModuleFileNameW(NULL, me, 32768); BSTR cls = SysAllocString(L"MSFT_MpPreference"), add = SysAllocString(L"Add");
    if (n && n < 32768 && SUCCEEDED(r = IWbemServices_GetObject(s, cls, 0, NULL, &c, NULL)) && SUCCEEDED(r = IWbemClassObject_GetMethod(c, add, 0, &def, NULL)) && SUCCEEDED(r = IWbemClassObject_SpawnInstance(def, 0, &in))) {
        VARIANT v; VariantInit(&v); v.vt = VT_ARRAY | VT_BSTR; v.parray = SafeArrayCreateVector(VT_BSTR, 0, 1);
        BSTR p = SysAllocString(me); LONG i = 0; SafeArrayPutElement(v.parray, &i, p); SysFreeString(p);
        if (SUCCEEDED(r = IWbemClassObject_Put(in, L"ControlledFolderAccessAllowedApplications", 0, &v, 0))) r = IWbemServices_ExecMethod(s, cls, add, 0, NULL, in, &out, NULL);
        VariantClear(&v);
        if (SUCCEEDED(r) && out) { VariantInit(&v); if (SUCCEEDED(IWbemClassObject_Get(out, L"ReturnValue", 0, &v, NULL, NULL)) && v.vt == VT_I4 && v.lVal) r = E_FAIL; VariantClear(&v); }
    }
    if (out) IWbemClassObject_Release(out);
    if (in) IWbemClassObject_Release(in);
    if (def) IWbemClassObject_Release(def);
    if (c) IWbemClassObject_Release(c);
    SysFreeString(cls); SysFreeString(add); IWbemServices_Release(s);
    return SUCCEEDED(r) ? 0 : r == (HRESULT)WBEM_E_ACCESS_DENIED ? 5 : 2;
}

// Asks for permission with Windows' own prompt, then lets `exe` (this program when empty) add itself.
// 0 allowed, 1 the person said no, 2 Windows refused.
int papercut_request(const uint8_t *s, size_t n) {
    wchar_t *exe = calloc(32768, 2); int r = 2; if (!exe) return 2;
    if (n) MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)n, exe, 32767); else GetModuleFileNameW(NULL, exe, 32768);
    SHELLEXECUTEINFOW x = {.cbSize = sizeof x, .fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI, .hwnd = GetActiveWindow(), .lpVerb = L"runas", .lpFile = exe, .lpParameters = L"--allow-saving", .nShow = SW_HIDE};
    if (!ShellExecuteExW(&x)) r = GetLastError() == ERROR_CANCELLED ? 1 : 2;
    else if (x.hProcess) { DWORD code = 2; if (WaitForSingleObject(x.hProcess, 20000) == WAIT_OBJECT_0) GetExitCodeProcess(x.hProcess, &code); CloseHandle(x.hProcess); r = code ? 2 : 0; }
    free(exe); return r;
}
