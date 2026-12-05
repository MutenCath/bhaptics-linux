/*
 * test_openvr_shim.c — exercises the shim against mock_openvr.c.
 *
 * Links the shim directly, loads the mock as the "real" backend through
 * BHAPTICS_OPENVR_REAL, and verifies:
 *   - IVRSystem_026::TriggerHapticPulse calls through and emits /vest/tap
 *   - IVRInput_011::TriggerHapticVibrationAction maps the origin and emits
 *   - left-hand controller index 1 becomes side "left"
 */
#define _GNU_SOURCE
#define OPENVR_API_EXPORTS 1
#include "openvr/openvr_capi.h"
#include "openvr_globals.h"

#include <arpa/inet.h>
#include <dlfcn.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static size_t str_adv(const char *s) {
    size_t n = strlen(s) + 1;
    return n + ((4u - (n & 3u)) & 3u);
}

static int expect_tap(int fd, const char *want_side) {
    char buf[256];
    struct sockaddr_in from;
    socklen_t fromlen = sizeof(from);
    ssize_t n = recvfrom(fd, buf, sizeof(buf), 0,
                         (struct sockaddr *)&from, &fromlen);
    if (n <= 0) {
        fprintf(stderr, "no UDP packet\n");
        return 1;
    }
    const char *addr = buf;
    const char *tags = buf + str_adv(addr);
    const char *side = tags + str_adv(tags);
    if (strcmp(addr, "/vest/tap") != 0) {
        fprintf(stderr, "bad address %s\n", addr);
        return 1;
    }
    if (strcmp(tags, ",sfi") != 0) {
        fprintf(stderr, "bad type tags %s\n", tags);
        return 1;
    }
    if (strcmp(side, want_side) != 0) {
        fprintf(stderr, "expected side %s, got %s\n", want_side, side);
        return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <mock-openvr.so>\n", argv[0]);
        return 2;
    }
    setenv("BHAPTICS_OPENVR_REAL", argv[1], 1);

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        perror("socket");
        return 2;
    }
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        return 2;
    }
    socklen_t alen = sizeof(addr);
    getsockname(fd, (struct sockaddr *)&addr, &alen);
    char port[16];
    snprintf(port, sizeof(port), "%u", (unsigned)ntohs(addr.sin_port));
    setenv("BHAPTICS_OPENVR_PORT", port, 1);
    struct timeval tv = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    EVRInitError err = EVRInitError_VRInitError_None;
    struct VR_IVRSystem_FnTable *sys = (struct VR_IVRSystem_FnTable *)
        VR_GetGenericInterface("FnTable:IVRSystem_026", &err);
    if (!sys || !sys->TriggerHapticPulse) {
        fprintf(stderr, "no IVRSystem proxy\n");
        return 1;
    }
    sys->TriggerHapticPulse(1, 0, 50000);
    if (expect_tap(fd, "left"))
        return 1;

    struct VR_IVRInput_FnTable *input = (struct VR_IVRInput_FnTable *)
        VR_GetGenericInterface("FnTable:IVRInput_011", &err);
    if (!input || !input->TriggerHapticVibrationAction) {
        fprintf(stderr, "no IVRInput proxy\n");
        return 1;
    }
    input->TriggerHapticVibrationAction(0, 0.0f, 0.25f, 100.0f, 0.5f, 1);
    if (expect_tap(fd, "left"))
        return 1;

    void *mock = dlopen(argv[1], RTLD_NOW);
    if (mock) {
        int (*count)(void) = (int (*)(void))dlsym(mock, "mock_pulse_count");
        if (count && count() != 2) {
            fprintf(stderr, "expected 2 call-throughs, got %d\n", count());
            return 1;
        }
    }
    puts("ok: OpenVR shim captured both haptic APIs");
    return 0;
}
