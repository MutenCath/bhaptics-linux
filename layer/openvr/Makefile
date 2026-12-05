# Makefile — bhaptics OpenVR haptics shim (PoC)
#  make            -> Linux libbhaptics_openvr.so
#  make windows    -> Windows openvr_api.dll (winegcc)
#  make test       -> mock-backend harness (Linux)
#  make clean

CC       ?= gcc
WINCC    ?= x86_64-w64-mingw32-gcc
CFLAGS   ?= -O2 -g -std=c99 -Wall -Wextra -Werror -Wno-unused-variable -Wno-typedef-redefinition -fPIC -Ivendor
WINFLAGS ?= -O2 -g -std=c99 -Wall -Wextra -Werror -Wno-unused-variable -Wno-typedef-redefinition -Ivendor
LDLIBS   ?= -ldl

TARGET  := libbhaptics_openvr.so
WIN_DLL := openvr_api.dll
MOCK    := libopenvr_mock.so
TESTBIN := test_openvr_shim
HEADER  := vendor/openvr/openvr_capi.h openvr_globals.h

.PHONY: all windows test clean

all: $(TARGET)

$(TARGET): bhaptics_openvr_shim.c $(HEADER)
	$(CC) $(CFLAGS) -shared -o $@ bhaptics_openvr_shim.c $(LDLIBS)

$(WIN_DLL): bhaptics_openvr_shim.c $(HEADER)
	$(WINCC) $(WINFLAGS) -shared -o $@ bhaptics_openvr_shim.c -lws2_32

$(MOCK): mock_openvr.c $(HEADER)
	$(CC) $(CFLAGS) -shared -o $@ mock_openvr.c

$(TESTBIN): test_openvr_shim.c bhaptics_openvr_shim.c $(HEADER)
	$(CC) $(CFLAGS) -o $@ test_openvr_shim.c bhaptics_openvr_shim.c $(LDLIBS)

test: $(TESTBIN) $(MOCK)
	./$(TESTBIN) ./$(MOCK)

windows: $(WIN_DLL)

clean:
	rm -f $(TARGET) $(WIN_DLL) $(MOCK) $(TESTBIN)
