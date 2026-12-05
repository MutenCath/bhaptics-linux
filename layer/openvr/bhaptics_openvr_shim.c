/*
 * bhaptics_openvr_shim.c — OpenVR haptics capture (PoC)
 *
 * Loads as an openvr_api.dll / libopenvr_api.so replacement, forwards every
 * OpenVR call to the real runtime, and wraps IVRSystem::TriggerHapticPulse and
 * IVRInput::TriggerHapticVibrationAction to mirror the vibration to the
 * bhaptics-linux daemon's OSC endpoint:
 *
 *     /vest/tap  <left|right|both>  <amplitude 0..1>  <duration ms>
 *
 * The real library is loaded from:
 *   Linux:   $BHAPTICS_OPENVR_REAL, else RTLD_NEXT, else libopenvr_api.so
 *   Windows: $BHAPTICS_OPENVR_REAL, else openvr_api_real.dll
 *
 * Install the Windows DLL as openvr_api.dll next to a renamed
 * openvr_api_real.dll (see install-proton.sh). The Linux .so is intended for
 * LD_PRELOAD shims of native OpenVR apps.
 *
 * Best effort: the original OpenVR call is always made first, and a missing
 * daemon or failed UDP send can never change the game's return value.
 *
 * License: GPL-3.0-or-later (matches the bhaptics-linux repository).
 * Vendored OpenVR C API header: BSD-3-Clause (see vendor/openvr/NOTICE).
 */
#define OPENVR_API_EXPORTS 1
#define _GNU_SOURCE
#include "openvr/openvr_capi.h"
#include "openvr_globals.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#define BHAPTICS_SOCKET SOCKET
#define BHAPTICS_INVALID INVALID_SOCKET
#define bh_close closesocket
#else
#include <arpa/inet.h>
#include <dlfcn.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>
#define BHAPTICS_SOCKET int
#define BHAPTICS_INVALID (-1)
#define bh_close close
#endif

#define BHAPTICS_LOG_ENV "BHAPTICS_OPENVR_LOG"
#define BHAPTICS_PORT_ENV "BHAPTICS_OPENVR_PORT"
#define BHAPTICS_OSC_ADDRESS "/vest/tap"
#define BHAPTICS_OSC_PORT 9001
#define BHAPTICS_SYSTEM_VERSION "IVRSystem_026"
#define BHAPTICS_INPUT_VERSION "IVRInput_011"
#define BHAPTICS_MAX_MS 2000

/* ------------------------------------------------------------------ */
/* logging (env-gated)                                                */
/* ------------------------------------------------------------------ */
static int bhaptics_logging(void) {
    static int cached = 0, enabled = 0;
    if (!cached) {
        enabled = getenv(BHAPTICS_LOG_ENV) != NULL;
        cached = 1;
    }
    return enabled;
}
#define LOGF(...)                                                  \
    do {                                                           \
        if (bhaptics_logging())                                    \
            fprintf(stderr, "bhaptics-openvr: " __VA_ARGS__);      \
    } while (0)

/* ------------------------------------------------------------------ */
/* real-library loading                                               */
/* ------------------------------------------------------------------ */
static void *bhaptics_real_sym(const char *name) {
#ifdef _WIN32
    static HMODULE backend;
    static int loaded;
    if (!loaded) {
        loaded = 1;
        const char *env = getenv("BHAPTICS_OPENVR_REAL");
        if (env && *env)
            backend = LoadLibraryA(env);
        if (!backend) {
            char path[MAX_PATH];
            HMODULE self;
            if (GetModuleHandleExA(
                    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                    | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    (LPCSTR)&bhaptics_real_sym, &self)
                    && GetModuleFileNameA(self, path, MAX_PATH)) {
                char *slash = strrchr(path, '\\');
                if (slash) {
                    strcpy(slash + 1, "openvr_api_real.dll");
                    backend = LoadLibraryA(path);
                }
            }
        }
        if (!backend)
            backend = LoadLibraryA("openvr_api_real.dll");
    }
    if (!backend)
        return NULL;
    return (void *)GetProcAddress(backend, name);
#else
    static void *backend;
    static int loaded;
    if (!loaded) {
        loaded = 1;
        const char *env = getenv("BHAPTICS_OPENVR_REAL");
        if (env && *env)
            backend = dlopen(env, RTLD_NOW | RTLD_LOCAL);
        if (!backend)
            backend = dlopen("libopenvr_api.so", RTLD_NOW | RTLD_LOCAL);
    }
    void *sym = backend ? dlsym(backend, name) : NULL;
    if (!sym)
        sym = dlsym(RTLD_NEXT, name);
    return sym;
#endif
}

/* ------------------------------------------------------------------ */
/* OSC 1.0 -> daemon                                                  */
/* ------------------------------------------------------------------ */
static size_t osc_put_string(uint8_t *buf, const char *s) {
    size_t len = strlen(s) + 1;
    size_t pad = (4u - (len & 3u)) & 3u;
    memcpy(buf, s, len);
    memset(buf + len, 0, pad);
    return len + pad;
}

static size_t osc_put_u32(uint8_t *buf, uint32_t v) {
    v = htonl(v);
    memcpy(buf, &v, sizeof(v));
    return sizeof(v);
}

static size_t osc_put_f32(uint8_t *buf, float f) {
    union {
        float f;
        uint32_t u;
    } bits = {f};
    return osc_put_u32(buf, bits.u);
}

static void bhaptics_send_tap(const char *side, float amp, int32_t ms) {
    static BHAPTICS_SOCKET sock = BHAPTICS_INVALID;
    static int port = -1;
    uint8_t packet[128];
    size_t off = 0;

    if (sock == BHAPTICS_INVALID) {
#ifdef _WIN32
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
            return;
#endif
        sock = socket(AF_INET, SOCK_DGRAM, 0);
        if (sock == BHAPTICS_INVALID) {
            LOGF("socket() failed\n");
            return;
        }
    }
    if (port < 0) {
        const char *env = getenv(BHAPTICS_PORT_ENV);
        port = (env && *env) ? atoi(env) : BHAPTICS_OSC_PORT;
        if (port <= 0 || port > 65535)
            port = BHAPTICS_OSC_PORT;
    }

    off += osc_put_string(packet + off, BHAPTICS_OSC_ADDRESS);
    off += osc_put_string(packet + off, ",sfi");
    off += osc_put_string(packet + off, side);
    off += osc_put_f32(packet + off, amp);
    off += osc_put_u32(packet + off, (uint32_t)ms);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (sendto(sock, (const char *)packet, (int)off, 0,
               (const struct sockaddr *)&addr, sizeof(addr)) < 0)
        LOGF("sendto() failed\n");
}

static void bhaptics_tap(const char *side, float amp, int32_t ms) {
    if (amp < 0.0f)
        amp = 0.5f;
    if (amp > 1.0f)
        amp = 1.0f;
    if (ms < 1)
        ms = 1;
    if (ms > BHAPTICS_MAX_MS)
        ms = BHAPTICS_MAX_MS;
    bhaptics_send_tap(side, amp, ms);
}

/* ------------------------------------------------------------------ */
/* interface proxies                                                  */
/* ------------------------------------------------------------------ */
static struct VR_IVRSystem_FnTable g_system_proxy;
static struct VR_IVRSystem_FnTable *g_system_real;
static struct VR_IVRInput_FnTable g_input_proxy;
static struct VR_IVRInput_FnTable *g_input_real;

static const char *bhaptics_side_for_device(TrackedDeviceIndex_t idx) {
    if (g_system_real && g_system_real->GetTrackedDeviceIndexForControllerRole) {
        TrackedDeviceIndex_t left =
            g_system_real->GetTrackedDeviceIndexForControllerRole(
                ETrackedControllerRole_TrackedControllerRole_LeftHand);
        TrackedDeviceIndex_t right =
            g_system_real->GetTrackedDeviceIndexForControllerRole(
                ETrackedControllerRole_TrackedControllerRole_RightHand);
        if (left != k_unTrackedDeviceIndexInvalid && idx == left)
            return "left";
        if (right != k_unTrackedDeviceIndexInvalid && idx == right)
            return "right";
    }
    return "both";
}

static void OPENVR_FNTABLE_CALLTYPE
bhaptics_trigger_haptic(TrackedDeviceIndex_t idx, uint32_t axis,
                        unsigned short us_duration) {
    if (g_system_real && g_system_real->TriggerHapticPulse)
        g_system_real->TriggerHapticPulse(idx, axis, us_duration);
    int32_t ms = us_duration / 1000;
    if (ms <= 0)
        ms = 100;
    bhaptics_tap(bhaptics_side_for_device(idx), 0.8f, ms);
}

static EVRInputError OPENVR_FNTABLE_CALLTYPE
bhaptics_trigger_vibration(VRActionHandle_t action, float start, float duration,
                           float frequency, float amplitude,
                           VRInputValueHandle_t restrict_to_device) {
    EVRInputError err = EVRInputError_VRInputError_InvalidParam;
    const char *side = "both";
    if (g_input_real && g_input_real->TriggerHapticVibrationAction)
        err = g_input_real->TriggerHapticVibrationAction(
            action, start, duration, frequency, amplitude, restrict_to_device);
    if (g_input_real && g_input_real->GetOriginTrackedDeviceInfo
            && restrict_to_device) {
        InputOriginInfo_t info;
        memset(&info, 0, sizeof(info));
        if (g_input_real->GetOriginTrackedDeviceInfo(
                restrict_to_device, &info, sizeof(info)) == EVRInputError_VRInputError_None)
            side = bhaptics_side_for_device(info.trackedDeviceIndex);
    }
    int32_t ms = (int32_t)(duration * 1000.0f);
    if (ms <= 0)
        ms = 100;
    bhaptics_tap(side, amplitude, ms);
    return err;
}

/* ------------------------------------------------------------------ */
/* exported OpenVR C API                                              */
/* ------------------------------------------------------------------ */
typedef intptr_t (*init_fn)(EVRInitError *, EVRApplicationType);
typedef void (*shutdown_fn)(void);
typedef bool (*bool_fn)(void);
typedef intptr_t (*generic_fn)(const char *, EVRInitError *);
typedef const char *(*error_string_fn)(EVRInitError);

S_API intptr_t VR_InitInternal(EVRInitError *peError, EVRApplicationType eType) {
    init_fn fn = (init_fn)bhaptics_real_sym("VR_InitInternal");
    if (!fn) {
        if (peError)
            *peError = EVRInitError_VRInitError_Init_InstallationNotFound;
        return 0;
    }
    return fn(peError, eType);
}

typedef uint32_t (OPENVR_FNTABLE_CALLTYPE *init2_fn)(
    EVRInitError *, EVRApplicationType, const char *);

S_API uint32_t OPENVR_FNTABLE_CALLTYPE
VR_InitInternal2(EVRInitError *peError, EVRApplicationType eType,
                 const char *startup_info) {
    init2_fn fn = (init2_fn)bhaptics_real_sym("VR_InitInternal2");
    if (!fn) {
        if (peError)
            *peError = EVRInitError_VRInitError_Init_InstallationNotFound;
        return 0;
    }
    return fn(peError, eType, startup_info);
}

S_API void VR_ShutdownInternal(void) {
    shutdown_fn fn = (shutdown_fn)bhaptics_real_sym("VR_ShutdownInternal");
    if (fn)
        fn();
}

S_API bool VR_IsHmdPresent(void) {
    bool_fn fn = (bool_fn)bhaptics_real_sym("VR_IsHmdPresent");
    return fn ? fn() : 0;
}

S_API intptr_t VR_GetGenericInterface(const char *version,
                                      EVRInitError *peError) {
    generic_fn fn = (generic_fn)bhaptics_real_sym("VR_GetGenericInterface");
    if (!fn) {
        if (peError)
            *peError = EVRInitError_VRInitError_Init_InstallationNotFound;
        return 0;
    }
    intptr_t real = fn(version, peError);
    if (!real || !version || getenv("DISABLE_BHAPTICS_OPENVR"))
        return real;

    if (strstr(version, "IVRSystem")) {
        if (!strstr(version, BHAPTICS_SYSTEM_VERSION)) {
            LOGF("not wrapping %s (only %s)\n", version, BHAPTICS_SYSTEM_VERSION);
            return real;
        }
        g_system_real = (struct VR_IVRSystem_FnTable *)real;
        memcpy(&g_system_proxy, g_system_real, sizeof(g_system_proxy));
        g_system_proxy.TriggerHapticPulse = bhaptics_trigger_haptic;
        return (intptr_t)&g_system_proxy;
    }
    if (strstr(version, "IVRInput")) {
        if (!strstr(version, BHAPTICS_INPUT_VERSION)) {
            LOGF("not wrapping %s (only %s)\n", version, BHAPTICS_INPUT_VERSION);
            return real;
        }
        g_input_real = (struct VR_IVRInput_FnTable *)real;
        memcpy(&g_input_proxy, g_input_real, sizeof(g_input_proxy));
        g_input_proxy.TriggerHapticVibrationAction = bhaptics_trigger_vibration;
        return (intptr_t)&g_input_proxy;
    }
    return real;
}

S_API bool VR_IsRuntimeInstalled(void) {
    bool_fn fn = (bool_fn)bhaptics_real_sym("VR_IsRuntimeInstalled");
    return fn ? fn() : 0;
}

typedef uint32_t (OPENVR_FNTABLE_CALLTYPE *token_fn)(void);
typedef bool (OPENVR_FNTABLE_CALLTYPE *valid_fn)(const char *);
typedef bool (*runtime_path_fn)(char *, uint32_t, uint32_t *);
typedef const char *(*error_string2_fn)(EVRInitError);
typedef const char *(*runtime_string_fn)(void);

S_API uint32_t OPENVR_FNTABLE_CALLTYPE VR_GetInitToken(void) {
    token_fn fn = (token_fn)bhaptics_real_sym("VR_GetInitToken");
    return fn ? fn() : 0;
}

S_API bool OPENVR_FNTABLE_CALLTYPE
VR_IsInterfaceVersionValid(const char *version) {
    valid_fn fn = (valid_fn)bhaptics_real_sym("VR_IsInterfaceVersionValid");
    return fn ? fn(version) : 0;
}

S_API bool VR_GetRuntimePath(char *buffer, uint32_t size, uint32_t *required) {
    runtime_path_fn fn =
        (runtime_path_fn)bhaptics_real_sym("VR_GetRuntimePath");
    return fn ? fn(buffer, size, required) : 0;
}

S_API const char *VR_GetStringForHmdError(EVRInitError error) {
    error_string2_fn fn =
        (error_string2_fn)bhaptics_real_sym("VR_GetStringForHmdError");
    return fn ? fn(error) : "OpenVR backend not found";
}

S_API const char *VR_RuntimePath(void) {
    runtime_string_fn fn = (runtime_string_fn)bhaptics_real_sym("VR_RuntimePath");
    return fn ? fn() : "";
}

S_API const char *VR_GetVRInitErrorAsSymbol(EVRInitError error) {
    error_string_fn fn =
        (error_string_fn)bhaptics_real_sym("VR_GetVRInitErrorAsSymbol");
    return fn ? fn(error) : "EVRInitError_VRInitError_Init_InstallationNotFound";
}

S_API const char *VR_GetVRInitErrorAsEnglishDescription(EVRInitError error) {
    error_string_fn fn = (error_string_fn)
        bhaptics_real_sym("VR_GetVRInitErrorAsEnglishDescription");
    return fn ? fn(error) : "OpenVR backend not found";
}
