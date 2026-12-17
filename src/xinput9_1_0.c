// Yoku's Island Express windowed / borderless fix.
//
// The game only allows windowed and borderless modes when the desktop runs at 60 Hz,
// because it advances one game step per presented frame. This DLL, placed beside
// Yoku.exe as XINPUT9_1_0.dll, does three things:
//   1. Reports 60 Hz to the game's refresh-rate queries (EnumDisplaySettingsW,
//      GetDeviceCaps VREFRESH), so windowed and borderless modes are allowed.
//   2. Paces presents to 60 per second on faster desktops (sync interval 2 at 120 Hz,
//      or a timer when vsync is off), so the game runs at its normal speed.
//   3. Forwards XInputGetState to the real XInput9_1_0.dll in System32, so
//      controllers keep working.
// A short log is written to yoku-windowed.log beside the DLL.

#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdio.h>
#include <share.h>

// ---- Log -------------------------------------------------------------------------------

static FILE *g_log;

static void logmsg(const char *fmt, ...) {
    if (!g_log) return;
    va_list a; va_start(a, fmt); vfprintf(g_log, fmt, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
}

// ---- Refresh-rate queries: always answer 60 Hz -----------------------------------------

static BOOL (WINAPI *real_EnumDisplaySettingsW)(LPCWSTR, DWORD, DEVMODEW *);
static int (WINAPI *real_GetDeviceCaps)(HDC, int);
static int g_real_hz;  // the desktop's actual refresh rate

static BOOL WINAPI hook_EnumDisplaySettingsW(LPCWSTR dev, DWORD mode, DEVMODEW *dm) {
    BOOL r = real_EnumDisplaySettingsW(dev, mode, dm);
    if (r && dm && (mode == ENUM_CURRENT_SETTINGS || mode == ENUM_REGISTRY_SETTINGS)) {
        static int n;
        if (n++ < 20) logmsg("EnumDisplaySettingsW(mode=%d) %lux%lu @ %lu Hz -> 60 Hz", (int)mode, dm->dmPelsWidth, dm->dmPelsHeight, dm->dmDisplayFrequency);
        dm->dmDisplayFrequency = 60;
    }
    return r;
}

static int WINAPI hook_GetDeviceCaps(HDC dc, int index) {
    int r = real_GetDeviceCaps(dc, index);
    if (index == VREFRESH) {
        static int n;
        if (n++ < 20) logmsg("GetDeviceCaps(VREFRESH) %d -> 60", r);
        return 60;
    }
    return r;
}

// ---- Frame pacing: keep the game at 60 presents per second -----------------------------

static HRESULT (WINAPI *real_D3D11CreateDevice)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
static HRESULT (STDMETHODCALLTYPE *real_Present)(IDXGISwapChain *, UINT, UINT);
static HRESULT (STDMETHODCALLTYPE *real_Present1)(IDXGISwapChain1 *, UINT, UINT, const DXGI_PRESENT_PARAMETERS *);
static HRESULT (STDMETHODCALLTYPE *real_CreateSwapChain)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **);
static HRESULT (STDMETHODCALLTYPE *real_CreateSwapChainForHwnd)(IDXGIFactory2 *, IUnknown *, HWND, const DXGI_SWAP_CHAIN_DESC1 *, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *, IDXGIOutput *, IDXGISwapChain1 **);

// Replace one entry of a COM object's vtable (shared by every object of that class).
static void patch_vtbl(void *obj, int idx, void *hook, void **orig) {
    void **vt = *(void ***)obj;
    if (vt[idx] == hook) return;
    DWORD old;
    VirtualProtect(&vt[idx], sizeof(void *), PAGE_READWRITE, &old);
    if (!*orig) *orig = vt[idx];
    vt[idx] = hook;
    VirtualProtect(&vt[idx], sizeof(void *), old, &old);
}

static LARGE_INTEGER g_freq, g_last, g_stat_start;
static int g_frames;

// With vsync on, wait N vblanks per frame (2 at 120 Hz); with vsync off, sleep to the next 1/60 s slot.
static UINT pace(UINT sync) {
    UINT mult = (UINT)((g_real_hz + 30) / 60);
    if (!g_freq.QuadPart) { QueryPerformanceFrequency(&g_freq); QueryPerformanceCounter(&g_last); g_stat_start = g_last; }
    if (sync >= 1 && mult >= 2) {
        sync = mult > 4 ? 4 : mult;
    } else if (g_real_hz > 61) {
        LONGLONG step = g_freq.QuadPart / 60, now;
        LARGE_INTEGER t;
        for (;;) {
            QueryPerformanceCounter(&t); now = t.QuadPart;
            LONGLONG left = g_last.QuadPart + step - now;
            if (left <= 0) break;
            if (left * 1000 / g_freq.QuadPart > 2) Sleep(1); else YieldProcessor();
        }
        g_last.QuadPart = (now - g_last.QuadPart > step * 3) ? now : g_last.QuadPart + step;
    }
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    g_frames++;
    double secs = (double)(t.QuadPart - g_stat_start.QuadPart) / g_freq.QuadPart;
    if (secs >= 5.0) {
        static int n;
        if (n++ < 40) logmsg("fps %.1f (desktop %d Hz, sync interval %u)", g_frames / secs, g_real_hz, sync);
        g_frames = 0; g_stat_start = t;
    }
    return sync;
}

static HRESULT STDMETHODCALLTYPE hook_Present(IDXGISwapChain *sc, UINT sync, UINT flags) {
    if (!(flags & DXGI_PRESENT_TEST)) sync = pace(sync);
    return real_Present(sc, sync, flags);
}

static HRESULT STDMETHODCALLTYPE hook_Present1(IDXGISwapChain1 *sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS *pp) {
    if (!(flags & DXGI_PRESENT_TEST)) sync = pace(sync);
    return real_Present1(sc, sync, flags, pp);
}

static void hook_swapchain(IUnknown *sc) {
    patch_vtbl(sc, 8, hook_Present, (void **)&real_Present);
    IDXGISwapChain1 *sc1 = NULL;
    if (SUCCEEDED(IUnknown_QueryInterface(sc, &IID_IDXGISwapChain1, (void **)&sc1))) {
        patch_vtbl(sc1, 22, hook_Present1, (void **)&real_Present1);
        IDXGISwapChain1_Release(sc1);
    }
    logmsg("swap chain hooked");
}

static HRESULT STDMETHODCALLTYPE hook_CreateSwapChain(IDXGIFactory *f, IUnknown *dev, DXGI_SWAP_CHAIN_DESC *d, IDXGISwapChain **out) {
    HRESULT r = real_CreateSwapChain(f, dev, d, out);
    if (SUCCEEDED(r) && out && *out) {
        logmsg("CreateSwapChain windowed=%d %ux%u", d ? d->Windowed : -1, d ? d->BufferDesc.Width : 0, d ? d->BufferDesc.Height : 0);
        hook_swapchain((IUnknown *)*out);
    }
    return r;
}

static HRESULT STDMETHODCALLTYPE hook_CreateSwapChainForHwnd(IDXGIFactory2 *f, IUnknown *dev, HWND w, const DXGI_SWAP_CHAIN_DESC1 *d, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fs, IDXGIOutput *o, IDXGISwapChain1 **out) {
    HRESULT r = real_CreateSwapChainForHwnd(f, dev, w, d, fs, o, out);
    if (SUCCEEDED(r) && out && *out) {
        logmsg("CreateSwapChainForHwnd windowed=%d", fs ? fs->Windowed : -1);
        hook_swapchain((IUnknown *)*out);
    }
    return r;
}

// Once the game has a D3D11 device, hook its DXGI factory so we see the swap chain it creates.
static HRESULT WINAPI hook_D3D11CreateDevice(IDXGIAdapter *a, D3D_DRIVER_TYPE t, HMODULE s, UINT fl, const D3D_FEATURE_LEVEL *lv, UINT nlv, UINT sdk, ID3D11Device **dev, D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx) {
    HRESULT r = real_D3D11CreateDevice(a, t, s, fl, lv, nlv, sdk, dev, got, ctx);
    if (SUCCEEDED(r) && dev && *dev) {
        IDXGIDevice *dd = NULL; IDXGIAdapter *ad = NULL; IDXGIFactory *fa = NULL; IDXGIFactory2 *fa2 = NULL;
        if (SUCCEEDED(ID3D11Device_QueryInterface(*dev, &IID_IDXGIDevice, (void **)&dd)) &&
            SUCCEEDED(IDXGIDevice_GetAdapter(dd, &ad)) &&
            SUCCEEDED(IDXGIAdapter_GetParent(ad, &IID_IDXGIFactory, (void **)&fa))) {
            patch_vtbl(fa, 10, hook_CreateSwapChain, (void **)&real_CreateSwapChain);
            if (SUCCEEDED(IDXGIFactory_QueryInterface(fa, &IID_IDXGIFactory2, (void **)&fa2))) {
                patch_vtbl(fa2, 15, hook_CreateSwapChainForHwnd, (void **)&real_CreateSwapChainForHwnd);
                IDXGIFactory2_Release(fa2);
            }
            logmsg("D3D11 device created, factory hooked");
        }
        if (fa) IDXGIFactory_Release(fa);
        if (ad) IDXGIAdapter_Release(ad);
        if (dd) IDXGIDevice_Release(dd);
    }
    return r;
}

// ---- Install: patch the game's import table ---------------------------------------------

// Replace one import of a module (IAT hook). Returns 1 if the import was found.
static int patch_iat(HMODULE mod, const char *dll, const char *func, void *hook, void **orig) {
    BYTE *base = (BYTE *)mod;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!d.VirtualAddress) return 0;
    for (IMAGE_IMPORT_DESCRIPTOR *imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + d.VirtualAddress); imp->Name; imp++) {
        if (_stricmp((char *)(base + imp->Name), dll)) continue;
        IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        IMAGE_THUNK_DATA *iat = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; names++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
            if (strcmp((char *)ibn->Name, func)) continue;
            DWORD old;
            VirtualProtect(&iat->u1.Function, sizeof(void *), PAGE_READWRITE, &old);
            *orig = (void *)iat->u1.Function;
            iat->u1.Function = (ULONG_PTR)hook;
            VirtualProtect(&iat->u1.Function, sizeof(void *), old, &old);
            return 1;
        }
    }
    return 0;
}

static void install(void) {
    HMODULE game = GetModuleHandleW(NULL);
    DEVMODEW dm = { .dmSize = sizeof dm };
    if (EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm)) g_real_hz = (int)dm.dmDisplayFrequency;
    int a = patch_iat(game, "USER32.dll", "EnumDisplaySettingsW", hook_EnumDisplaySettingsW, (void **)&real_EnumDisplaySettingsW);
    int b = patch_iat(game, "GDI32.dll", "GetDeviceCaps", hook_GetDeviceCaps, (void **)&real_GetDeviceCaps);
    int c = patch_iat(game, "d3d11.dll", "D3D11CreateDevice", hook_D3D11CreateDevice, (void **)&real_D3D11CreateDevice);
    if (!a) real_EnumDisplaySettingsW = EnumDisplaySettingsW;
    if (!b) real_GetDeviceCaps = GetDeviceCaps;
    logmsg("desktop %d Hz; hooks: EnumDisplaySettingsW=%d GetDeviceCaps=%d D3D11CreateDevice=%d", g_real_hz, a, b, c);
}

// ---- XInput forwarding -------------------------------------------------------------------

typedef DWORD (WINAPI *XInputGetState_t)(DWORD, void *);
static XInputGetState_t real_XInputGetState;

__declspec(dllexport) DWORD WINAPI XInputGetState(DWORD user, void *state) {
    if (!real_XInputGetState) {
        wchar_t p[MAX_PATH];
        GetSystemDirectoryW(p, MAX_PATH);
        wcscat_s(p, MAX_PATH, L"\\XInput9_1_0.dll");
        HMODULE m = LoadLibraryW(p);
        real_XInputGetState = m ? (XInputGetState_t)GetProcAddress(m, "XInputGetState") : NULL;
        if (!real_XInputGetState) return ERROR_DEVICE_NOT_CONNECTED;
    }
    return real_XInputGetState(user, state);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        wchar_t p[MAX_PATH];
        DWORD n = GetModuleFileNameW(inst, p, MAX_PATH);
        while (n && p[n - 1] != L'\\') n--;
        p[n] = 0;
        wcscat_s(p, MAX_PATH, L"yoku-windowed.log");
        g_log = _wfsopen(p, L"w", _SH_DENYNO);
        install();
    }
    return TRUE;
}
