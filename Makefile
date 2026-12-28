# SPDX-License-Identifier: MIT
# ardopb -- a rebuilt ARDOP HF data modem (see README.md).
#
# Build requirements (Debian/Ubuntu):
#   sudo apt install build-essential                  # ardopb
#   sudo apt install libcmocka-dev                     # to run `make test-core`
#
# On Windows, build in an MSYS2 MINGW64 shell (see .github/workflows/test.yml
# for the exact package list). Binaries get a .exe suffix; check-pure,
# check-headers and check-standalone are Linux-hosted and refuse to run there.
#
# From Linux, cross-compiling catches Windows-only defects without waiting for
# CI -- notably the LLP64 `long` width, where a signed/unsigned mix involving
# uint32_t warns on Windows and is silently fine here:
#   sudo apt install gcc-mingw-w64-x86-64
#   make CC=x86_64-w64-mingw32-gcc
#
# Targets:
#   make               ardopb (the default)
#   make ardopb        the modem
#   make pcap-dump     ardop-pcap-dump, which prints an ardopb --capture file
#   make test-core     the in-process unit/integration tests (needs cmocka)
#   make check-pure    assert core/ has no mutable globals and no allocation
#   make check-headers assert every core/ header compiles standalone
#   make check-standalone  assert core/ links with only libm
#   make golden-core / golden-shell / golden-tx   conformance vs the frozen corpus
#   make clean

.PHONY: all core test-core check-pure check-headers check-standalone \
	golden-core golden-shell golden-tx golden-resample clean

# `all` is the default goal explicitly. Without this the first non-pattern rule
# in the file wins -- which was shell/backend_alsa.o, so a bare `make` built one
# object and stopped, and CI's "build" step proved nothing about ardopb.
.DEFAULT_GOAL := all

CC = gcc
CFLAGS = -g -MMD $(PLATFORM_CPPFLAGS)

# --- host detection --------------------------------------------------------
#
# The Windows build is MSYS2 + MinGW-w64 (see .github/workflows/test.yml), so
# the strict flag set below is the same compiler's and needs no translation.
# Only three things actually differ: the executable suffix, the socket library,
# and which audio backend exists.
#
# A cross-compile counts as Windows too:
#
#   make CC=x86_64-w64-mingw32-gcc
#
# which is worth having on a Linux workstation. `long` is 32 bits on Windows
# and 64 on Linux, so a signed/unsigned mix involving uint32_t warns on one and
# is silently fine on the other -- a class of defect that otherwise only ever
# surfaces in CI.
WINDOWS := $(if $(findstring mingw,$(CC)),1,$(if $(filter Windows_NT,$(OS)),1,))

ifeq ($(WINDOWS),1)
EXE = .exe
# MinGW's printf is msvcrt's unless asked otherwise, and msvcrt has no %zu --
# it prints the literal text "zu". shell/ and test/golden/ use %zu throughout.
PLATFORM_CPPFLAGS = -D__USE_MINGW_ANSI_STDIO=1
PLATFORM_LDLIBS = -lws2_32
# ardopb ships as a single copyable file; only the desktop app needs DLLs.
STATIC = -static
# miniaudio only: there is no ALSA here. WASAPI needs ole32/avrt; winmm is the
# fallback backend. miniaudio loads them at run time, but the stubs are linked.
AUDIO_BACKEND_OBJS = $(MA_OBJS)
AUDIO_LDLIBS = -lole32 -lwinmm -lavrt
# SetupAPI enumerates HID interfaces for CM108 keying. hid.dll itself is loaded
# at run time, so it needs no import library. Both ship with Windows: this is a
# link addition, not a dependency an operator installs.
PTT_LDLIBS = -lsetupapi
else
EXE =
PLATFORM_CPPFLAGS =
# sys.c uses pthreads for the timed semaphore the audio callbacks post to.
PLATFORM_LDLIBS = -lpthread
STATIC =
# One audio backend on every platform. miniaudio dlopen()s ALSA, PulseAudio and
# JACK at run time rather than linking them, so there is no -lasound and no
# libasound2-dev build dependency -- a smaller footprint than the dedicated
# ALSA backend this replaced, not a larger one.
AUDIO_BACKEND_OBJS = $(MA_OBJS)
AUDIO_LDLIBS = -ldl
PTT_LDLIBS =
endif

# The miniaudio backend and everything it needs. ptt.o is here rather than in
# SHELL_OBJS because it talks to serial ports and rigctld -- it is device code.
MA_OBJS = shell/backend_ma.o shell/ma_impl.o shell/audio_devices.o \
	shell/ptt.o shell/ptt_cat.o shell/flrig.o shell/ptt_cm108.o shell/usbtopo.o \
	shell/serialports.o \
	shell/radios.o

# core/ is held to a strict standard: -Werror and no mutable global state
# (enforced by check-pure).  The shell/ layer composes it under the same flags.
CORE_CFLAGS = -std=c11 -Wall -Wextra -Werror -Wmissing-prototypes \
	-Wstrict-prototypes -Wshadow -Wconversion -Wcast-qual -Wwrite-strings
CORE_CPPFLAGS = -Icore

# --- core/ : the pure modem + protocol library -----------------------------
CORE_OBJS = \
	core/codec/crc.o \
	core/codec/dataframe.o \
	core/codec/frame.o \
	core/codec/locator.o \
	core/codec/packed6.o \
	core/codec/rs.o \
	core/codec/stationid.o \
	core/modem/busy.o \
	core/modem/demodulate.o \
	core/modem/fft.o \
	core/modem/goertzel.o \
	core/modem/modulate.o \
	core/modem/rxquality.o \
	core/link/session.o \
	core/link/quality.o \
	core/link/bandwidth.o \
	core/link/datamodes.o \
	core/link/frames.o \
	core/link/link.o

# The waveform templates are large const tables, not protocol logic, so they
# live outside CORE_OBJS (and outside check-pure) but link into everything.
TEMPLATES = core/modem/templates.o

core/%.o: core/%.c
	$(CC) $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<

# --- shell/ : the I/O-free runtime + the platform backends -----------------
SHELL_OBJS = shell/runtime.o shell/loop.o shell/host.o shell/telemetry.o \
	shell/capture.o shell/wavwriter.o shell/ring.o shell/resample.o \
	shell/net.o shell/sys.o shell/fault.o shell/settings.o shell/build.o

shell/%.o: shell/%.c
	$(CC) -I. $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<

#
# The build identifier, for a fault report.
#
# Two problems, and the stamp file solves both. The identifier changes on every
# commit, so a -D on the global flags would rebuild the whole tree each time;
# and make cannot see that the value changed, so without a file it would rebuild
# nothing. The recipe therefore writes the value to a stamp only when it
# differs, and one object depends on the stamp.
#
# A release tarball has no git repository. `git describe` fails there and the
# identifier becomes "unknown", which is the honest answer.
#
# --match 'v*' is load-bearing, and a plain --tags is wrong here for two
# reasons:
#
#   1. `continuous` is a *moving* tag. The publish job runs `git tag -f
#      continuous` on every push to main, so a count of commits after it means
#      something different tomorrow, and two machines with different fetch
#      states print different strings for the same commit.
#   2. The tags 1.0.4.1.3 and 2.0.3.2.1 are inherited ardopcf release tags. A
#      build of this software must not report one of them as its own version.
#
# So only a `v*` tag counts. Until this project makes one, --always supplies the
# abbreviated commit, which is the whole of what is known.
#
BUILD_ID   := $(shell git describe --tags --always --dirty --match 'v*' 2>/dev/null || echo unknown)
BUILD_DATE := $(shell date -u +%Y-%m-%d 2>/dev/null || echo unknown)

# FORCE rather than marking the stamp itself .PHONY. A .PHONY target is always
# out of date, so shell/build.o would rebuild -- and everything would relink --
# on every single make. With FORCE the recipe still runs every time, but it only
# touches the stamp when the value differs, so the timestamp is what carries the
# information and one object rebuilds only on a new commit.
shell/build_id.stamp: FORCE
	@printf '%s' '$(BUILD_ID)' > $@.new
	@if cmp -s $@.new $@; then rm -f $@.new; else mv $@.new $@; fi

FORCE:
.PHONY: FORCE

shell/build.o: shell/build.c shell/build_id.stamp
	$(CC) -I. $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) \
		-DARDOP_BUILD_ID='"$(BUILD_ID)"' \
		-DARDOP_BUILD_DATE='"$(BUILD_DATE)"' -c -o $@ $<

# The impure device files need POSIX/GNU feature macros the strict -std=c11
# withholds: sockets, usleep, struct timespec, CLOCK_MONOTONIC. These are the
# only place the macros appear.
shell/host_tcp.o: shell/host_tcp.c
	$(CC) -I. -D_DEFAULT_SOURCE $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<
shell/telemetry_tcp.o: shell/telemetry_tcp.c
	$(CC) -I. -D_DEFAULT_SOURCE $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<
shell/backend_null.o: shell/backend_null.c
	$(CC) -I. -D_DEFAULT_SOURCE $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<
# net.c and sys.c are the two files that include an OS header, so they are the
# two that need the feature macros: getaddrinfo, sigaction, CLOCK_MONOTONIC.
shell/net.o: shell/net.c
	$(CC) -I. -D_DEFAULT_SOURCE $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<
shell/sys.o: shell/sys.c
	$(CC) -I. -D_GNU_SOURCE $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<
shell/ptt.o: shell/ptt.c
	$(CC) -I. -D_DEFAULT_SOURCE $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<
# ptt_cm108.c reads sysfs (dirent) on Linux and SetupAPI on Windows; ptt_cat.c is
# pure and needs nothing, but shares the rule for symmetry.
shell/ptt_cm108.o: shell/ptt_cm108.c
	$(CC) -I. -D_DEFAULT_SOURCE $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<
# serialports.c walks sysfs on Linux and SetupAPI on Windows.
shell/serialports.o: shell/serialports.c
	$(CC) -I. -D_DEFAULT_SOURCE $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<
# usbtopo.c walks sysfs: dirent and readlink.
shell/usbtopo.o: shell/usbtopo.c
	$(CC) -I. -D_DEFAULT_SOURCE $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<

# shell/ma_impl.c is the ONE translation unit in the tree not held to
# -Wall -Wextra -Werror. It contains a single #include of the vendored
# miniaudio -- ~93,000 lines that were not written to this project's bar and
# never will be. Containing it in one file is the price of not writing four
# native audio backends; see third_party/README.md. Everything we wrote against
# it (backend_ma.c, audio_devices.c) is held to the full bar as usual.
shell/ma_impl.o: shell/ma_impl.c third_party/miniaudio.h
	$(CC) -I. -std=gnu11 -w -g -MMD -c -o $@ $<
shell/backend_ma.o: shell/backend_ma.c
	$(CC) -I. -D_GNU_SOURCE $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<
shell/audio_devices.o: shell/audio_devices.c
	$(CC) -I. -D_GNU_SOURCE $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) -c -o $@ $<

core: $(CORE_OBJS) $(SHELL_OBJS)

# --- ardopb : the modem ----------------------------------------------------
ARDOPB_OBJS = shell/main.o shell/backend_null.o \
	shell/backend_tci.o shell/tci_proto.o shell/rigctl_tcp.o \
	shell/rig_only.o shell/telemetry_tcp.o \
	shell/host_tcp.o \
	$(AUDIO_BACKEND_OBJS)

ardopb$(EXE): $(CORE_OBJS) $(TEMPLATES) $(SHELL_OBJS) $(ARDOPB_OBJS)
	$(CC) $(STATIC) $^ -o $@ $(AUDIO_LDLIBS) $(PTT_LDLIBS) $(PLATFORM_LDLIBS) -lm

# A convenience alias so `make ardopb` works where the real file is ardopb.exe.
# Guarded, because on Linux the two names are the same and it would be circular.
ifneq ($(EXE),)
.PHONY: ardopb
ardopb: ardopb$(EXE)
endif

# --- ardop-pcap-dump : prints a session that ardopb --capture wrote --------
.PHONY: pcap-dump
pcap-dump: tools/ardop-pcap-dump$(EXE)
tools/ardop-pcap-dump$(EXE): tools/ardop_pcap_dump.c core/codec/frame.o \
		shell/capture.o shell/sys.o
	$(CC) $(STATIC) -I. $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) $^ -o $@ \
		$(PLATFORM_LDLIBS)

all: ardopb$(EXE)

# --- mechanical guarantees on core/ ----------------------------------------
#
# These three read ELF with objdump/nm and are Linux-hosted. They prove
# properties of source that every platform shares, so running them once on the
# Linux CI job proves them for the Windows build too (analysis/14 Decision 6).
#
# On Windows they refuse rather than pass. core/README.md is explicit that a
# rule which cannot be mechanically enforced is only guidance -- so a developer
# there must not be able to believe they ran the check when they did not.
ifeq ($(WINDOWS),1)
check-pure check-headers check-standalone:
	@echo "$@: Linux-hosted (objdump/nm on ELF sections). It proves a property"; \
	echo "of shared source and is run once, on the Linux CI job. Not run here."; \
	exit 1
else

# check-pure: core/ has no mutable global state and no allocation, so it can be
# driven from an embedded shell or another language.  The test is which ELF
# *section* a symbol lands in: .data/.bss/*COM* are genuinely writable; .rodata
# and .data.rel.ro* (a const table with relocations) are read-only once loaded.
check-pure: $(CORE_OBJS)
	@fail=0; \
	for o in $(CORE_OBJS); do \
		syms=`objdump -t $$o \
			| grep -E '[[:space:]](\.data|\.bss|\*COM\*)[[:space:]]' \
			|| true`; \
		if [ -n "$$syms" ]; then \
			echo "FAIL: $$o has mutable global state:"; \
			echo "$$syms" | sed 's/^/    /'; fail=1; \
		fi; \
		alloc=`nm --undefined-only $$o \
			| grep -E ' U (malloc|calloc|realloc|free|strdup)$$' || true`; \
		if [ -n "$$alloc" ]; then \
			echo "FAIL: $$o allocates:"; \
			echo "$$alloc" | sed 's/^/    /'; fail=1; \
		fi; \
	done; \
	if [ $$fail -ne 0 ]; then exit 1; fi; \
	echo "check-pure: $(words $(CORE_OBJS)) object(s), no mutable globals, no allocation"

# check-headers: every core/ header compiles standalone.
check-headers:
	@for h in `find core -name '*.h'`; do \
		echo "#include \"$${h#core/}\"" > /tmp/ardop-hdr-$$$$.c; \
		echo "int main(void){return 0;}" >> /tmp/ardop-hdr-$$$$.c; \
		$(CC) $(CORE_CPPFLAGS) $(CORE_CFLAGS) -fsyntax-only \
			/tmp/ardop-hdr-$$$$.c || exit 1; \
		rm -f /tmp/ardop-hdr-$$$$.c; \
	done; \
	echo "check-headers: all core headers compile standalone"

# check-standalone: the whole core links into a program with only libm.  A core
# object that grew a dependency on ALSA, sockets or anything else fails here.
check-standalone: $(CORE_OBJS) $(TEMPLATES)
	@tmp=`mktemp -d`; \
	printf 'int main(void){return 0;}\n' > $$tmp/m.c; \
	if $(CC) $$tmp/m.c $(CORE_OBJS) $(TEMPLATES) -lm -o $$tmp/standalone \
			2>$$tmp/err; then \
		echo "check-standalone: core links with only -lm"; rm -rf $$tmp; \
	else \
		echo "FAIL: core needs more than libm:"; cat $$tmp/err; \
		rm -rf $$tmp; exit 1; \
	fi

endif   # WINDOWS

# --- in-process tests ------------------------------------------------------
CORE_TESTS = \
	test/core/test_link$(EXE) \
	test/core/test_loopback$(EXE) \
	test/core/test_runtime$(EXE) \
	test/core/test_loop$(EXE) \
	test/core/test_host$(EXE) \
	test/core/test_telemetry$(EXE) \
	test/core/test_capture$(EXE) \
	test/core/test_wavwriter$(EXE) \
	test/core/test_ring$(EXE) \
	test/core/test_resample$(EXE) \
	test/core/test_audio_devices$(EXE) \
	test/core/test_settings$(EXE) \
	test/core/test_ptt$(EXE) \
	test/core/test_usbtopo$(EXE) \
	test/core/test_memarq$(EXE) \
	test/core/test_busy$(EXE) \
	test/core/test_backend_ma$(EXE) \
	test/core/test_tci$(EXE)

define newline


endef

test-core: $(CORE_TESTS)
	$(foreach test, $(CORE_TESTS), @echo $(test):$(newline)@$(test)$(newline))

test/core/setup.o: test/core/setup.c
	$(CC) $(CFLAGS) -c -o $@ $<

# The ring's ordering guarantee needs two threads and a sanitizer, so it is not
# part of test-core. Linux-hosted for the same reason check-pure is: it proves a
# property of portable source, and MinGW has no ThreadSanitizer.
.PHONY: test-ring-tsan
test-ring-tsan: test/core/stress_ring.c shell/ring.c
	@$(CC) -std=c11 -Wall -Wextra -Werror -I. $(CORE_CPPFLAGS) -g -O1 \
		-fsanitize=thread $^ -o test/core/stress_ring -lpthread
	@test/core/stress_ring

# test_audio_devices needs the enumeration half of MA_OBJS: the resolution rule
# is pure, but the test also enumerates against miniaudio's synthetic backend so
# it exercises the real path on both hosts with no sound card.
test/core/test_audio_devices$(EXE): test/core/test_audio_devices.c $(CORE_OBJS) \
		$(TEMPLATES) $(SHELL_OBJS) $(MA_OBJS) test/core/setup.o
	$(CC) $(CORE_CPPFLAGS) -I. -Itest/core $(CFLAGS) \
		$< $(CORE_OBJS) $(TEMPLATES) $(SHELL_OBJS) $(MA_OBJS) \
		test/core/setup.o \
		-lcmocka $(AUDIO_LDLIBS) $(PTT_LDLIBS) $(PLATFORM_LDLIBS) -lm -o $@

# test_usbtopo needs the topology walk and the radio table, both in MA_OBJS.
test/core/test_usbtopo$(EXE): test/core/test_usbtopo.c $(CORE_OBJS) \
		$(TEMPLATES) $(SHELL_OBJS) $(MA_OBJS) test/core/setup.o
	$(CC) $(CORE_CPPFLAGS) -I. -Itest/core $(CFLAGS) \
		$< $(CORE_OBJS) $(TEMPLATES) $(SHELL_OBJS) $(MA_OBJS) \
		test/core/setup.o \
		-lcmocka $(AUDIO_LDLIBS) $(PTT_LDLIBS) $(PLATFORM_LDLIBS) -lm -o $@

# The TCI wire format and the rigctld answers, with no backend behind them.
test/core/test_tci$(EXE): test/core/test_tci.c shell/tci_proto.o \
		shell/rigctl_tcp.o shell/net.o test/core/setup.o
	$(CC) $(CORE_CPPFLAGS) -I. -Itest/core $(CFLAGS) \
		$< shell/tci_proto.o shell/rigctl_tcp.o shell/net.o \
		test/core/setup.o \
		-lcmocka $(PLATFORM_LDLIBS) -lm -o $@

# Two ardopb processes, each on its own mock Thetis, holding a real ARQ session.
# Needs python3 and about a minute. Not part of test-core: it runs in real time.
.PHONY: test-cat
test-cat: ardopb$(EXE)
	python3 test/cat/run.py ./ardopb$(EXE)

.PHONY: test-tci
test-tci: ardopb$(EXE)
	python3 test/tci/run.py ./ardopb$(EXE)

# test_ptt needs the keying objects, which live in MA_OBJS.
test/core/test_ptt$(EXE): test/core/test_ptt.c $(CORE_OBJS) $(TEMPLATES) \
		$(SHELL_OBJS) $(MA_OBJS) test/core/setup.o
	$(CC) $(CORE_CPPFLAGS) -I. -Itest/core $(CFLAGS) \
		$< $(CORE_OBJS) $(TEMPLATES) $(SHELL_OBJS) $(MA_OBJS) \
		test/core/setup.o \
		-lcmocka $(AUDIO_LDLIBS) $(PTT_LDLIBS) $(PLATFORM_LDLIBS) -lm -o $@

# The tests link the core, the shell runtime and the templates; no old code.
test/core/test_%$(EXE): test/core/test_%.c $(CORE_OBJS) $(TEMPLATES) $(SHELL_OBJS) \
		test/core/setup.o
	$(CC) $(CORE_CPPFLAGS) -I. -Itest/core $(CFLAGS) \
		$< $(CORE_OBJS) $(TEMPLATES) $(SHELL_OBJS) test/core/setup.o \
		-lcmocka $(PLATFORM_LDLIBS) -lm -o $@

# The miniaudio backend test needs the backend and its vendored implementation,
# which are not in SHELL_OBJS. It runs against miniaudio's synthetic null
# device, so it needs no sound card and passes identically in CI on both hosts.
test/core/test_backend_ma$(EXE): test/core/test_backend_ma.c $(CORE_OBJS) \
		$(TEMPLATES) $(SHELL_OBJS) $(MA_OBJS) test/core/setup.o
	$(CC) $(CORE_CPPFLAGS) -I. -Itest/core $(CFLAGS) \
		$< $(CORE_OBJS) $(TEMPLATES) $(SHELL_OBJS) $(MA_OBJS) \
		test/core/setup.o \
		-lcmocka $(AUDIO_LDLIBS) $(PTT_LDLIBS) $(PLATFORM_LDLIBS) -lm -o $@

# --- measurement (not part of the test sweep) ------------------------------
#
# memarq_bench drives the Memory-ARQ measurements in analysis/18. It is slow and
# reports numbers rather than pass/fail, so it is built on request, not by
# `make` or `make test-core`.
.PHONY: memarq-bench
memarq-bench: tools/memarq_bench$(EXE)
tools/memarq_bench$(EXE): tools/memarq_bench.c $(CORE_OBJS) $(TEMPLATES)
	$(CC) $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) \
		$< $(CORE_OBJS) $(TEMPLATES) $(PLATFORM_LDLIBS) -lm -o $@

# --- golden-corpus conformance (see test/golden/README.md) -----------------
#
# The frozen corpus of ardopcf-generated TX audio and recordings is the
# regression net now that the reference implementation is gone: golden-core /
# golden-shell decode the recordings through the core and the assembled shell,
# and golden-tx checks the modulator's TX audio bit-for-bit.
GOLDEN_SHELL_H = test/golden/golden_wav.h test/golden/golden_shell.h

test/golden/core_decode_wav$(EXE): test/golden/core_decode_wav.c \
		test/golden/golden_wav.h $(CORE_OBJS) $(TEMPLATES)
	$(CC) $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) \
		$< $(CORE_OBJS) $(TEMPLATES) $(PLATFORM_LDLIBS) -lm -o $@
golden-core: test/golden/core_decode_wav$(EXE)
	cd test/golden && ./test_golden_core.py

test/golden/shell_decode_wav$(EXE): test/golden/shell_decode_wav.c \
		$(GOLDEN_SHELL_H) $(CORE_OBJS) \
		$(SHELL_OBJS) $(TEMPLATES)
	$(CC) -I. $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) \
		$< $(CORE_OBJS) $(SHELL_OBJS) $(TEMPLATES) $(PLATFORM_LDLIBS) \
		-lm -o $@
# The resampler against real modulated audio, not synthetic tones. See the
# harness comment: -alias adds an out-of-band interferer that naive decimation
# folds into the middle of the passband, so a decimator with no anti-alias filter
# passes golden-resample and fails golden-resample-alias.
test/golden/resample_decode_wav$(EXE): test/golden/resample_decode_wav.c $(GOLDEN_SHELL_H) \
		$(CORE_OBJS) $(SHELL_OBJS) $(TEMPLATES)
	$(CC) $(CORE_CPPFLAGS) -I. $(CFLAGS) $(CORE_CFLAGS) \
		$< $(CORE_OBJS) $(SHELL_OBJS) $(TEMPLATES) $(PLATFORM_LDLIBS) \
		-lm -o $@

.PHONY: golden-resample golden-resample-alias
golden-resample: test/golden/resample_decode_wav$(EXE)
	@for r in 8000 22050 24000 44100 48000 96000 192000; do \
		echo "device at $$r Hz:"; \
		( cd test/golden && \
		  GOLDEN_DECODE_BIN="./resample_decode_wav$(EXE) -r $$r" \
			./test_golden_core.py ) || exit 1; \
	done

golden-resample-alias: test/golden/resample_decode_wav$(EXE)
	@for r in 44100 48000; do \
		echo "device at $$r Hz, with an interferer:"; \
		( cd test/golden && \
		  GOLDEN_DECODE_BIN="./resample_decode_wav$(EXE) -r $$r -alias" \
			./test_golden_core.py ) || exit 1; \
	done

golden-shell: test/golden/shell_decode_wav$(EXE)
	cd test/golden && GOLDEN_DECODE_BIN=./shell_decode_wav$(EXE) ./test_golden_core.py

test/golden/shell_tx_wav$(EXE): test/golden/shell_tx_wav.c $(CORE_OBJS) $(TEMPLATES)
	$(CC) $(CORE_CPPFLAGS) $(CFLAGS) $(CORE_CFLAGS) \
		$< $(CORE_OBJS) $(TEMPLATES) $(PLATFORM_LDLIBS) -lm -o $@
golden-tx: test/golden/shell_tx_wav$(EXE)
	cd test/golden && ./test_golden_tx.py

# Pull in -MMD dependency files so a changed header rebuilds its dependents.
-include core/*/*.d shell/*.d test/core/*.d

clean:
	rm -f -- ardopb$(EXE) tools/ardop-pcap-dump$(EXE) \
		$(CORE_OBJS) $(CORE_OBJS:.o=.d) \
		$(TEMPLATES) $(TEMPLATES:.o=.d) \
		shell/*.o shell/*.d \
		test/core/*.o test/core/*.d $(CORE_TESTS) \
		test/core/stress_ring$(EXE) \
		test/golden/core_decode_wav$(EXE) test/golden/shell_decode_wav$(EXE) \
		test/golden/shell_tx_wav$(EXE) test/golden/resample_decode_wav$(EXE) \
		test/golden/*.d \
		tools/memarq_bench$(EXE) tools/*.d
