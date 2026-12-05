/*
 * mock_openvr.c — tiny fake libopenvr_api.so for test_openvr_shim.
 *
 * Exposes just enough of the OpenVR C API for the shim's wrapper test:
 * an IVRSystem table with controller roles + TriggerHapticPulse, and an
 * IVRInput table with haptic vibration + origin lookup.
 */
#define OPENVR_API_EXPORTS 1
#include "openvr/openvr_capi.h"
#include "openvr_globals.h"

#include <string.h>

static struct VR_IVRSystem_FnTable g_system;
static struct VR_IVRInput_FnTable g_input;
static int g_pulses;

static TrackedDeviceIndex_t mock_role(ETrackedControllerRole role) {
    if (role == ETrackedControllerRole_TrackedControllerRole_LeftHand)
        return 1;
    if (role == ETrackedControllerRole_TrackedControllerRole_RightHand)
        return 2;
    return k_unTrackedDeviceIndexInvalid;
}

static void OPENVR_FNTABLE_CALLTYPE mock_trigger(
        TrackedDeviceIndex_t idx, uint32_t axis, unsigned short duration) {
    (void)idx;
    (void)axis;
    (void)duration;
    g_pulses++;
}

static EVRInputError OPENVR_FNTABLE_CALLTYPE mock_vibration(
        VRActionHandle_t action, float start, float duration, float frequency,
        float amplitude, VRInputValueHandle_t restrict_device) {
    (void)action;
    (void)start;
    (void)duration;
    (void)frequency;
    (void)amplitude;
    (void)restrict_device;
    g_pulses++;
    return EVRInputError_VRInputError_None;
}

static EVRInputError OPENVR_FNTABLE_CALLTYPE mock_origin(
        VRInputValueHandle_t origin, InputOriginInfo_t *info, uint32_t size) {
    (void)origin;
    if (!info || size < sizeof(*info))
        return EVRInputError_VRInputError_InvalidParam;
    info->trackedDeviceIndex = 1;  /* left hand */
    return EVRInputError_VRInputError_None;
}

S_API intptr_t VR_GetGenericInterface(const char *version,
                                      EVRInitError *error) {
    if (error)
        *error = EVRInitError_VRInitError_None;
    if (version && strstr(version, "IVRSystem")) {
        if (!g_system.GetTrackedDeviceIndexForControllerRole) {
            g_system.GetTrackedDeviceIndexForControllerRole = mock_role;
            g_system.TriggerHapticPulse = mock_trigger;
        }
        return (intptr_t)&g_system;
    }
    if (version && strstr(version, "IVRInput")) {
        if (!g_input.TriggerHapticVibrationAction) {
            g_input.TriggerHapticVibrationAction = mock_vibration;
            g_input.GetOriginTrackedDeviceInfo = mock_origin;
        }
        return (intptr_t)&g_input;
    }
    return 0;
}

int mock_pulse_count(void) {
    return g_pulses;
}
