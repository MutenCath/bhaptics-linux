/*
 * The flat OpenVR C header deliberately leaves the global entry points
 * behind #if 0 (they are normally pulled from openvr.h in C++). A DLL/shim
 * needs them, so declare the small set here.
 */
#ifndef BHAPTICS_OPENVR_GLOBALS_H
#define BHAPTICS_OPENVR_GLOBALS_H

#include "openvr/openvr_capi.h"

S_API intptr_t VR_InitInternal(EVRInitError *peError, EVRApplicationType eType);
S_API uint32_t OPENVR_FNTABLE_CALLTYPE VR_InitInternal2(
    EVRInitError *peError, EVRApplicationType eType, const char *pStartupInfo);
S_API void VR_ShutdownInternal(void);
S_API bool VR_IsHmdPresent(void);
S_API intptr_t VR_GetGenericInterface(const char *pchInterfaceVersion,
                                      EVRInitError *peError);
S_API bool VR_IsRuntimeInstalled(void);
S_API const char *VR_GetVRInitErrorAsSymbol(EVRInitError error);
S_API const char *VR_GetVRInitErrorAsEnglishDescription(EVRInitError error);
S_API const char *VR_GetStringForHmdError(EVRInitError error);
S_API uint32_t OPENVR_FNTABLE_CALLTYPE VR_GetInitToken(void);
S_API bool OPENVR_FNTABLE_CALLTYPE VR_IsInterfaceVersionValid(
    const char *pchInterfaceVersion);
S_API bool VR_GetRuntimePath(char *pchPathBuffer, uint32_t unBufferSize,
                             uint32_t *punRequiredBufferSize);
S_API const char *VR_RuntimePath(void);

#endif
