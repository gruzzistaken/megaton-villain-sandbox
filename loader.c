/* MegaLoader: loads our own mods into Megaton Rainfall.
 *
 * The game asks Windows for dinput8.dll. This file has that name and sits in
 * the game folder, so it is loaded first; it passes everything on to the real
 * one. No game file is changed. Delete dinput8.dll to remove the loader.
 *
 * Nothing here depends on addresses inside the game. */
#define COBJMACROS
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <d3d11.h>
#include <dinput.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "megaloader.h"

#define GAME_EXE "MegatonRainfall.exe"
#define MAX_CALLBACKS 32
#define GRACE_MS 100            /* a key counts as let go after this long up */

static HMODULE self;
static char folder[MAX_PATH];   /* the game folder, ending in a backslash */
static CRITICAL_SECTION lock;
static int active;

/* ------------------------------------------------------------------ log */
static void log_line(const char *format, ...)
{
    char path[MAX_PATH + 32], line[1024];
    va_list args;
    FILE *file;
    SYSTEMTIME t;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    snprintf(path, sizeof path, "%sMods\\loader_log.txt", folder);
    file = fopen(path, "a");
    if (!file) return;
    GetLocalTime(&t);
    fprintf(file, "%02d:%02d:%02d.%03d %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, line);
    fclose(file);
}

/* Keeps one older log, so the file can't grow without end. */
static void trim_log(void)
{
    char path[MAX_PATH + 32], older[MAX_PATH + 32];
    WIN32_FILE_ATTRIBUTE_DATA info;
    snprintf(path, sizeof path, "%sMods\\loader_log.txt", folder);
    snprintf(older, sizeof older, "%sMods\\loader_log_old.txt", folder);
    if (GetFileAttributesExA(path, GetFileExInfoStandard, &info) && info.nFileSizeLow > 2000000)
        MoveFileExA(path, older, MOVEFILE_REPLACE_EXISTING);
}

/* Replaces one entry in a table of functions and returns the old one. */
static void *swap_pointer(void **slot, void *with)
{
    DWORD old;
    void *was = *slot;
    if (was == with) return NULL;
    if (!VirtualProtect(slot, sizeof *slot, PAGE_EXECUTE_READWRITE, &old)) return NULL;
    *slot = with;
    VirtualProtect(slot, sizeof *slot, old, &old);
    return was;
}

/* ----------------------------------------------------------- keys, frames */
static void (*callbacks[MAX_CALLBACKS])(void);
static int callback_count, block_keys;
static BYTE down[256], pressed[256], hidden[256];
static DWORD last_down[256];
static unsigned frames;

#ifdef LOADER_TEST
__declspec(dllexport) BYTE test_keys[256];
#endif

static int key_held(int key) { return key >= 0 && key < 256 && down[key]; }
static int key_pressed(int key) { return key >= 0 && key < 256 && pressed[key]; }
static void block_game_keys(int on) { block_keys = on; }
static void hide_key(int key, int on) { if (key >= 0 && key < 256) hidden[key] = on != 0; }

static void on_frame(void (*function)(void))
{
    if (function && callback_count < MAX_CALLBACKS) callbacks[callback_count++] = function;
}

static void guard_done(void);

/* Keys and mouse buttons go in the log, but only while the game is in front:
 * nothing typed in another program is ever looked at. */
static int game_in_front(void)
{
#ifdef LOADER_TEST
    return 1;
#else
    DWORD process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return process == GetCurrentProcessId();
#endif
}

static void log_input(int key, int is, DWORD now)
{
    static DWORD since[256];
    char name[64];
    if (is) since[key] = now;
    if (!GetKeyNameTextA((key & 0x7f) << 16 | (key & 0x80) << 17, name, sizeof name)) snprintf(name, sizeof name, "key 0x%02X", key);
    if (is) log_line("key down: %s", name);
    else log_line("key up: %s (held %.1f s)", name, (now - since[key]) / 1000.0);
}

static void log_mouse(DWORD now)
{
    static const struct { int code; const char *name; } buttons[] = {
        {VK_LBUTTON, "left"}, {VK_RBUTTON, "right"}, {VK_MBUTTON, "middle"}, {VK_XBUTTON1, "side 1"}, {VK_XBUTTON2, "side 2"}};
    static DWORD since[5];
    static BYTE was[5];
    int i;
    for (i = 0; i < 5; i++) {
        BYTE is = (GetAsyncKeyState(buttons[i].code) & 0x8000) != 0;
        if (is == was[i]) continue;
        was[i] = is;
        if (is) { since[i] = now; log_line("mouse down: %s", buttons[i].name); }
        else log_line("mouse up: %s (held %.1f s)", buttons[i].name, (now - since[i]) / 1000.0);
    }
}

static void new_frame(const BYTE *keys)
{
    DWORD now = GetTickCount();
    int i, front = game_in_front();
    if (front) log_mouse(now);
    for (i = 0; i < 256; i++) {
        BYTE is;
        if (keys[i] & 0x80) last_down[i] = now ? now : 1;
        is = last_down[i] && now - last_down[i] < GRACE_MS;
        pressed[i] = is && !down[i];
        if (front && is != down[i]) log_input(i, is, now);
        down[i] = is;
    }
    if (++frames == 600) guard_done();
    for (i = 0; i < callback_count; i++) callbacks[i]();
}

typedef HRESULT (WINAPI *GetStateFn)(IDirectInputDevice8A *, DWORD, void *);
typedef HRESULT (WINAPI *CreateDeviceFn)(IDirectInput8A *, REFGUID, IDirectInputDevice8A **, IUnknown *);
static GetStateFn real_get_state;
static CreateDeviceFn real_create_device;

static HRESULT WINAPI my_get_state(IDirectInputDevice8A *device, DWORD size, void *data)
{
    HRESULT result = real_get_state(device, size, data);
    if (size != 256 || !data) return result;        /* only the keyboard */
#ifdef LOADER_TEST
    memcpy(data, test_keys, 256);
    result = DI_OK;
#endif
    if (SUCCEEDED(result)) {
        new_frame(data);
        if (block_keys) {
            memset(data, 0, 256);
        } else {
            int i;
            for (i = 0; i < 256; i++) if (hidden[i]) ((BYTE *)data)[i] = 0;
        }
    }
    return result;
}

static HRESULT WINAPI my_create_device(IDirectInput8A *input, REFGUID which,
                                       IDirectInputDevice8A **device, IUnknown *outer)
{
    HRESULT result = real_create_device(input, which, device, outer);
    if (SUCCEEDED(result) && device && *device && !real_get_state) {
        real_get_state = (GetStateFn)swap_pointer((void **)&(*device)->lpVtbl->GetDeviceState, my_get_state);
        log_line(real_get_state ? "keyboard connected" : "could not connect to the keyboard");
    }
    return result;
}

/* --------------------------------------------------------- text on screen */
static char wanted[4096];
static int text_changed;

static void show_text(const char *text)
{
    EnterCriticalSection(&lock);
    if (strcmp(wanted, text ? text : "") != 0) {
        snprintf(wanted, sizeof wanted, "%s", text ? text : "");
        text_changed = 1;
    }
    LeaveCriticalSection(&lock);
}

static volatile float white;            /* how white the screen is, 0 to 1 */
static void flash(float amount) { white = amount > 0 ? amount < 1 ? amount : 1 : 0; }

typedef HRESULT (WINAPI *PresentFn)(IDXGISwapChain *, UINT, UINT);
typedef HRESULT (WINAPI *CreateFn)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *,
    UINT, UINT, const DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
typedef HRESULT (WINAPI *CompileFn)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);
static PresentFn real_present;
static CreateFn real_create;

static ID3D11Device *gpu;               /* the device the items below belong to */
static ID3D11DeviceContext *recorder;
static ID3D11VertexShader *vertex_shader;
static ID3D11PixelShader *pixel_shader, *white_shader;
static ID3D11SamplerState *sampler;
static ID3D11BlendState *blend, *white_blend;
static ID3D11RasterizerState *raster;
static ID3D11DepthStencilState *no_depth;
static ID3D11ShaderResourceView *picture;
static UINT picture_w, picture_h, made_for_height;
static int overlay_failed;

static const char shader_source[] =
    "Texture2D t:register(t0);SamplerState s:register(s0);"
    "struct V{float4 p:SV_Position;float2 u:TEXCOORD0;};"
    "V vs(uint i:SV_VertexID){V o;o.u=float2(i&1,i>>1);o.p=float4(o.u.x*2-1,1-o.u.y*2,0,1);return o;}"
    "float4 ps(V v):SV_Target{return t.Sample(s,v.u);}"
    "float4 white(V v):SV_Target{return float4(1,1,1,1);}";

#define RELEASE(x) do { if (x) { IUnknown_Release((IUnknown *)(x)); (x) = NULL; } } while (0)

static ID3DBlob *compile(CompileFn d3dcompile, const char *entry, const char *target)
{
    ID3DBlob *code = NULL, *errors = NULL;
    if (FAILED(d3dcompile(shader_source, sizeof shader_source - 1, NULL, NULL, NULL, entry, target, 0, 0, &code, &errors)))
        log_line("overlay: shader %s failed: %s", entry, errors ? (char *)ID3D10Blob_GetBufferPointer(errors) : "?");
    RELEASE(errors);
    return code;
}

static int setup_overlay(ID3D11Device *device)
{
    HMODULE compiler;
    CompileFn d3dcompile = NULL;
    ID3DBlob *vs, *ps, *ws;
    D3D11_SAMPLER_DESC sd = {0};
    D3D11_BLEND_DESC bd = {0};
    D3D11_RASTERIZER_DESC rd = {0};
    D3D11_DEPTH_STENCIL_DESC dd = {0};
    HRESULT hr = E_FAIL;

    RELEASE(recorder); RELEASE(vertex_shader); RELEASE(pixel_shader); RELEASE(sampler);
    RELEASE(white_shader); RELEASE(white_blend);
    RELEASE(blend); RELEASE(raster); RELEASE(no_depth); RELEASE(picture); RELEASE(gpu);
    made_for_height = 0;

    compiler = LoadLibraryA("D3DCompiler_47.dll");
    if (!compiler) compiler = LoadLibraryA("D3DCompiler_43.dll");
    if (compiler) d3dcompile = (CompileFn)(void *)GetProcAddress(compiler, "D3DCompile");
    if (!d3dcompile) { log_line("overlay: no shader compiler"); return 0; }

    vs = compile(d3dcompile, "vs", "vs_4_0");
    ps = compile(d3dcompile, "ps", "ps_4_0");
    ws = compile(d3dcompile, "white", "ps_4_0");
    if (vs && ps && ws) {
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = 7;
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        dd.FrontFace.StencilFailOp = dd.FrontFace.StencilDepthFailOp = dd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
        dd.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
        dd.BackFace = dd.FrontFace;
        if (SUCCEEDED(hr = ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(vs), ID3D10Blob_GetBufferSize(vs), NULL, &vertex_shader)) &&
            SUCCEEDED(hr = ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(ps), ID3D10Blob_GetBufferSize(ps), NULL, &pixel_shader)) &&
            SUCCEEDED(hr = ID3D11Device_CreateSamplerState(device, &sd, &sampler)) &&
            SUCCEEDED(hr = ID3D11Device_CreateBlendState(device, &bd, &blend)) &&
            SUCCEEDED(hr = ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(ws), ID3D10Blob_GetBufferSize(ws), NULL, &white_shader)) &&
            (bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_BLEND_FACTOR,
             bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_BLEND_FACTOR,
             SUCCEEDED(hr = ID3D11Device_CreateBlendState(device, &bd, &white_blend))) &&
            SUCCEEDED(hr = ID3D11Device_CreateRasterizerState(device, &rd, &raster)) &&
            SUCCEEDED(hr = ID3D11Device_CreateDepthStencilState(device, &dd, &no_depth)))
            hr = ID3D11Device_CreateDeferredContext(device, 0, &recorder);
    }
    RELEASE(vs); RELEASE(ps); RELEASE(ws);
    if (FAILED(hr)) { log_line("overlay: setup failed, code %08lx", hr); return 0; }
    gpu = device;
    ID3D11Device_AddRef(gpu);
    log_line("overlay ready");
    return 1;
}

/* Draws the text with Windows' own fonts into a picture for the graphics card. */
static void make_picture(const char *text, UINT screen_h)
{
    int size = screen_h / 40 < 14 ? 14 : (int)screen_h / 40, pad = size / 2, x, y;
    HDC dc = CreateCompatibleDC(NULL);
    HFONT font = CreateFontA(-size, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Segoe UI");
    HGDIOBJ old_font = SelectObject(dc, font), old_bitmap;
    RECT box = {0, 0, 0, 0};
    BITMAPINFO info = {0};
    HBITMAP bitmap;
    DWORD *pixels = NULL;

    RELEASE(picture);
    DrawTextA(dc, text, -1, &box, DT_CALCRECT | DT_NOPREFIX);
    picture_w = box.right + 2 * pad;
    picture_h = box.bottom + 2 * pad;
    if (picture_w > 4096) picture_w = 4096;
    if (picture_h > 4096) picture_h = 4096;
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = picture_w;
    info.bmiHeader.biHeight = -(LONG)picture_h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, (void **)&pixels, NULL, 0);
    if (bitmap) {
        D3D11_TEXTURE2D_DESC td = {0};
        D3D11_SUBRESOURCE_DATA data = {0};
        ID3D11Texture2D *texture = NULL;
        old_bitmap = SelectObject(dc, bitmap);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        OffsetRect(&box, pad, pad);
        DrawTextA(dc, text, -1, &box, DT_NOPREFIX);
        GdiFlush();
        for (y = 0; y < (int)picture_h; y++)
            for (x = 0; x < (int)picture_w; x++) {
                DWORD *p = &pixels[y * picture_w + x], c = *p & 255;
                *p = (170 + c * 85 / 255) << 24 | c << 16 | c << 8 | c;   /* white on see-through black */
            }
        td.Width = picture_w; td.Height = picture_h;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        data.pSysMem = pixels;
        data.SysMemPitch = picture_w * 4;
        if (SUCCEEDED(ID3D11Device_CreateTexture2D(gpu, &td, &data, &texture)))
            ID3D11Device_CreateShaderResourceView(gpu, (ID3D11Resource *)texture, NULL, &picture);
        RELEASE(texture);
        SelectObject(dc, old_bitmap);
        DeleteObject(bitmap);
    }
    SelectObject(dc, old_font);
    DeleteObject(font);
    DeleteDC(dc);
}

static void draw_overlay(IDXGISwapChain *chain)
{
    ID3D11Device *device = NULL;
    ID3D11DeviceContext *context = NULL;
    ID3D11Texture2D *back = NULL;
    ID3D11RenderTargetView *target = NULL;
    ID3D11CommandList *commands = NULL;
    D3D11_TEXTURE2D_DESC desc;
    char text[sizeof wanted];
    int changed;
    float bright = white;

    EnterCriticalSection(&lock);
    memcpy(text, wanted, sizeof text);
    changed = text_changed;
    text_changed = 0;
    LeaveCriticalSection(&lock);
    if ((!text[0] && bright <= 0) || overlay_failed) return;

    if (FAILED(IDXGISwapChain_GetDevice(chain, &IID_ID3D11Device, (void **)&device))) return;
    if (device != gpu && !setup_overlay(device)) { overlay_failed = 1; RELEASE(device); return; }
    if (SUCCEEDED(IDXGISwapChain_GetBuffer(chain, 0, &IID_ID3D11Texture2D, (void **)&back))) {
        ID3D11Texture2D_GetDesc(back, &desc);
        if (text[0] && (changed || desc.Height != made_for_height)) {
            made_for_height = desc.Height;
            make_picture(text, desc.Height);
        }
        if ((bright > 0 || (text[0] && picture)) && SUCCEEDED(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)back, NULL, &target))) {
            D3D11_VIEWPORT view = {(float)(desc.Width / 40), (float)(desc.Height / 12), (float)picture_w, (float)picture_h, 0, 1};
            ID3D11DeviceContext_OMSetRenderTargets(recorder, 1, &target, NULL);
            ID3D11DeviceContext_OMSetDepthStencilState(recorder, no_depth, 0);
            ID3D11DeviceContext_RSSetState(recorder, raster);
            ID3D11DeviceContext_IASetPrimitiveTopology(recorder, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            ID3D11DeviceContext_VSSetShader(recorder, vertex_shader, NULL, 0);
            if (bright > 0) {
                D3D11_VIEWPORT all = {0, 0, (float)desc.Width, (float)desc.Height, 0, 1};
                float factor[4] = {bright, bright, bright, bright};
                ID3D11DeviceContext_OMSetBlendState(recorder, white_blend, factor, 0xffffffff);
                ID3D11DeviceContext_RSSetViewports(recorder, 1, &all);
                ID3D11DeviceContext_PSSetShader(recorder, white_shader, NULL, 0);
                ID3D11DeviceContext_Draw(recorder, 4, 0);
            }
            if (text[0] && picture) {
                ID3D11DeviceContext_OMSetBlendState(recorder, blend, NULL, 0xffffffff);
                ID3D11DeviceContext_RSSetViewports(recorder, 1, &view);
                ID3D11DeviceContext_PSSetShader(recorder, pixel_shader, NULL, 0);
                ID3D11DeviceContext_PSSetSamplers(recorder, 0, 1, &sampler);
                ID3D11DeviceContext_PSSetShaderResources(recorder, 0, 1, &picture);
                ID3D11DeviceContext_Draw(recorder, 4, 0);
            }
            if (SUCCEEDED(ID3D11DeviceContext_FinishCommandList(recorder, FALSE, &commands))) {
                ID3D11Device_GetImmediateContext(device, &context);
                /* TRUE: the game's own drawing settings are put back afterwards */
                ID3D11DeviceContext_ExecuteCommandList(context, commands, TRUE);
                RELEASE(context);
            }
            RELEASE(commands);
        }
        RELEASE(target);
    }
    RELEASE(back);
    RELEASE(device);
}

static HRESULT WINAPI my_present(IDXGISwapChain *chain, UINT interval, UINT flags)
{
    if (!(flags & DXGI_PRESENT_TEST)) draw_overlay(chain);
    return real_present(chain, interval, flags);
}

static HRESULT WINAPI my_create(IDXGIAdapter *adapter, D3D_DRIVER_TYPE type, HMODULE software, UINT flags,
    const D3D_FEATURE_LEVEL *levels, UINT level_count, UINT sdk, const DXGI_SWAP_CHAIN_DESC *desc,
    IDXGISwapChain **chain, ID3D11Device **device, D3D_FEATURE_LEVEL *level, ID3D11DeviceContext **context)
{
    /* the overlay needs a recording context, which this flag forbids */
    HRESULT result = real_create(adapter, type, software, flags & ~D3D11_CREATE_DEVICE_SINGLETHREADED,
                                 levels, level_count, sdk, desc, chain, device, level, context);
    if (SUCCEEDED(result) && chain && *chain && !real_present) {
        real_present = (PresentFn)swap_pointer((void **)&(*chain)->lpVtbl->Present, my_present);
        log_line(real_present ? "screen connected" : "could not connect to the screen");
    }
    return result;
}

/* --------------------------------------------------------------- the mods */
static const MegaApi api = { MEGA_API_VERSION, log_line, on_frame, key_held, key_pressed, block_game_keys, show_text, hide_key, flash };

/* If the game closed too soon last time, start once without mods. */
static char guard_path[MAX_PATH + 32];
static void guard_done(void) { DeleteFileA(guard_path); }

static void load_mods(void)
{
    char pattern[MAX_PATH + 32], path[2 * MAX_PATH + 16];
    WIN32_FIND_DATAA found;
    HANDLE search, guard;

    snprintf(guard_path, sizeof guard_path, "%sMods\\starting.tmp", folder);
    if (GetFileAttributesA(guard_path) != INVALID_FILE_ATTRIBUTES) {
        DeleteFileA(guard_path);
        log_line("the game closed soon after starting last time, so no mods are loaded this once");
        return;
    }
    guard = CreateFileA(guard_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (guard != INVALID_HANDLE_VALUE) CloseHandle(guard);

    snprintf(pattern, sizeof pattern, "%sMods\\*.dll", folder);
    search = FindFirstFileA(pattern, &found);
    if (search == INVALID_HANDLE_VALUE) { log_line("no mods found"); return; }
    do {
        HMODULE mod;
        int (*start)(const MegaApi *);
        snprintf(path, sizeof path, "%sMods\\%s", folder, found.cFileName);
        mod = LoadLibraryA(path);
        if (!mod) { log_line("%s: could not load, code %lu", found.cFileName, GetLastError()); continue; }
        start = (int (*)(const MegaApi *))(void *)GetProcAddress(mod, "mod_start");
        if (!start) { log_line("%s: not a MegaLoader mod", found.cFileName); FreeLibrary(mod); continue; }
        log_line("%s: %s", found.cFileName, start(&api) ? "started" : "chose not to start");
    } while (FindNextFileA(search, &found));
    FindClose(search);
}

/* ---------------------------------------------------- standing in for dinput8 */
typedef HRESULT (WINAPI *DirectInput8CreateFn)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);

__declspec(dllexport) HRESULT WINAPI DirectInput8Create(HINSTANCE instance, DWORD version, REFIID which, LPVOID *out, LPUNKNOWN outer)
{
    static DirectInput8CreateFn real;
    static int mods_loaded;
    HRESULT result;
    if (!real) {
        char path[MAX_PATH + 16];
        HMODULE dll;
        GetSystemDirectoryA(path, MAX_PATH);
        strcat(path, "\\dinput8.dll");
        dll = LoadLibraryA(path);
        if (dll) real = (DirectInput8CreateFn)(void *)GetProcAddress(dll, "DirectInput8Create");
        if (!real) return E_FAIL;
    }
    result = real(instance, version, which, out, outer);
    if (active && SUCCEEDED(result) && out && *out) {
        IDirectInput8A *input = *out;
        if (!real_create_device)
            real_create_device = (CreateDeviceFn)swap_pointer((void **)&input->lpVtbl->CreateDevice, my_create_device);
        if (!mods_loaded) { mods_loaded = 1; load_mods(); }
    }
    return result;
}

/* Points the game's own D3D11CreateDeviceAndSwapChain entry at ours. */
static void connect_screen(void)
{
    BYTE *base = (BYTE *)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *dll = (IMAGE_IMPORT_DESCRIPTOR *)(base + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; dll->Name; dll++) {
        IMAGE_THUNK_DATA *name, *slot;
        if (_stricmp((char *)base + dll->Name, "d3d11.dll") != 0 || !dll->OriginalFirstThunk) continue;
        name = (IMAGE_THUNK_DATA *)(base + dll->OriginalFirstThunk);
        slot = (IMAGE_THUNK_DATA *)(base + dll->FirstThunk);
        for (; name->u1.AddressOfData; name++, slot++) {
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal)) continue;
            if (strcmp((char *)((IMAGE_IMPORT_BY_NAME *)(base + name->u1.AddressOfData))->Name, "D3D11CreateDeviceAndSwapChain") == 0)
                real_create = (CreateFn)swap_pointer((void **)&slot->u1.Function, my_create);
        }
    }
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        char *name;
        self = instance;
        DisableThreadLibraryCalls(instance);
        InitializeCriticalSection(&lock);
        GetModuleFileNameA(NULL, folder, sizeof folder);
        name = strrchr(folder, '\\');
        name = name ? name + 1 : folder;
        active = _stricmp(name, GAME_EXE) == 0;       /* stay out of the VR version */
        *name = 0;
        if (active) {
            trim_log();
            log_line("---- MegaLoader starting");
            connect_screen();
            if (!real_create) log_line("could not find the game's screen setup, so no text can be shown");
        }
    }
    return TRUE;
}
