/*
 * Windows-specific support (compiled only for Windows).
 *
 * - Console: the release is a GUI program (no console window). When it is
 *   started from a terminal it attaches to that console so command-line
 *   options and logs work as on other systems; otherwise log output goes
 *   to AlienResurrectionReborn.log in the data folder, for bug reports.
 * - HLSL: the Direct3D 12 backend needs DXBC shaders. The generated HLSL
 *   (shaders_gen.h) is compiled at start-up with d3dcompiler_47.dll, which
 *   ships with Windows 10 and 11.
 */
#ifdef _WIN32
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "win32_frame_cpu.h"
#include <d3dcompiler.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "identity.h"
#include "../render/render.h"
#include "../runtime/psx.h"

void win32_setup_console(const char *data_dir) {
    /* Preserve pipes and files selected by test runners. */
    DWORD output = GetFileType(GetStdHandle(STD_ERROR_HANDLE));
    if (output == FILE_TYPE_PIPE || output == FILE_TYPE_DISK)
        return;
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        freopen("CONOUT$", "w", stdout);
        freopen("CONOUT$", "w", stderr);
        return;
    }
    char path[1100];
    SDL_CreateDirectory(data_dir);
    snprintf(path, sizeof path, "%s/" ARLE_ID ".log", data_dir);
    if (freopen(path, "w", stderr))
        setvbuf(stderr, NULL, _IONBF, 0);
    freopen(path, "a", stdout);
}

/* Called only on transitions into/out of paced gameplay. These APIs
 * appeared after the initial Windows 10 release. Keep the default scheduler
 * if any are missing. Do not overwrite a selection made by a launcher. */
void win32_frame_cpu(bool active) {
#ifdef SYSTEM_CPU_SET_INFORMATION_PARKED
    typedef BOOL (WINAPI *Query)(HANDLE, PULONG, ULONG, PULONG);
    typedef BOOL (WINAPI *Select)(HANDLE, const ULONG *, ULONG);
    typedef BOOL (WINAPI *System)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
    static ULONG chosen[64], count;
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    Query thread = (Query)(void *)GetProcAddress(kernel, "GetThreadSelectedCpuSets");
    Select use = (Select)(void *)GetProcAddress(kernel, "SetThreadSelectedCpuSets");
    if (!thread || !use) return;
    HANDLE self = GetCurrentThread();
    ULONG current[64], n;
    if (!thread(self, current, 64, &n)) return;
    if (!active) {
        if (count && n == count && !memcmp(current, chosen, n * sizeof(ULONG)))
            use(self, NULL, 0);
        count = 0;
        return;
    }
    Query process = (Query)(void *)GetProcAddress(kernel, "GetProcessDefaultCpuSets");
    System system_sets = (System)(void *)GetProcAddress(kernel, "GetSystemCpuSetInformation");
    HANDLE app = GetCurrentProcess();
    SYSTEM_CPU_SET_INFORMATION info[64];
    DWORD_PTR allowed, all;
    GROUP_AFFINITY affinity;
    if (n || !process || !system_sets || !process(app, current, 64, &n) || n ||
        !GetProcessAffinityMask(app, &allowed, &all) || !all || allowed != all ||
        !GetThreadGroupAffinity(self, &affinity) || affinity.Mask != all ||
        !system_sets(info, sizeof info, &n, app, 0)) return;
    n = frame_cpu_ids(info, n, chosen);
    if (n && use(self, chosen, n)) count = n;
#else
    (void)active;
#endif
}

/* Coarse scheduled thread time, used only by the optional frame trace.
 * A long wall interval can include preemption or a blocked API call. */
uint64_t win32_thread_time_us(void) {
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return 0;
    uint64_t k = ((uint64_t)kernel.dwHighDateTime << 32) | kernel.dwLowDateTime;
    uint64_t u = ((uint64_t)user.dwHighDateTime << 32) | user.dwLowDateTime;
    return (k + u) / 10;
}

static pD3DCompile g_d3dcompile;

/* d3dcompiler_47.dll is present and compiles shader model 5.1 with
 * register spaces (checked once with a tiny shader; some replacements, e.g.
 * Wine's, do not), so Direct3D 12 can be offered */
bool render_hlsl_available(void) {
    static bool tried, ok;
    if (!tried) {
        tried = true;
        HMODULE m = LoadLibraryA("d3dcompiler_47.dll");
        if (m)
            g_d3dcompile = (pD3DCompile)(void *)GetProcAddress(m, "D3DCompile");
        static const char test[] =
            "cbuffer U : register(b0, space1) { float4 v; };\n"
            "float4 main(float4 p : TEXCOORD0) : SV_Position { return p * v; }\n";
        ID3DBlob *code = NULL, *errors = NULL;
        ok = g_d3dcompile && SUCCEEDED(g_d3dcompile(test, sizeof test - 1, "test.hlsl", NULL, NULL,
                                                    "main", "vs_5_1", 0, 0, &code, &errors));
        if (code)
            ID3D10Blob_Release(code);
        if (errors)
            ID3D10Blob_Release(errors);
        if (!ok)
            LOGW("render", "no usable d3dcompiler_47.dll (shader model 5.1): Direct3D 12 disabled");
    }
    return ok;
}

void *render_compile_hlsl(const char *src, const char *profile, size_t *size) {
    if (!render_hlsl_available()) {
        SDL_SetError("no usable d3dcompiler_47.dll");
        return NULL;
    }
    ID3DBlob *code = NULL, *errors = NULL;
    HRESULT hr = g_d3dcompile(src, strlen(src), "shader.hlsl", NULL, NULL, "main", profile,
                              D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    if (FAILED(hr) || !code) {
        SDL_SetError("HLSL (%s): %s", profile,
                     errors ? (const char *)ID3D10Blob_GetBufferPointer(errors) : "compile failed");
        if (errors)
            ID3D10Blob_Release(errors);
        if (code)
            ID3D10Blob_Release(code);
        return NULL;
    }
    if (errors)
        ID3D10Blob_Release(errors);
    *size = ID3D10Blob_GetBufferSize(code);
    void *out = SDL_malloc(*size);
    if (out)
        memcpy(out, ID3D10Blob_GetBufferPointer(code), *size);
    ID3D10Blob_Release(code);
    return out;
}
#endif
