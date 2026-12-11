# Neutrino userspace SDK build helpers.
#
# Runnable userspace programs are standalone packages in ../neutrino-packages.
# This Makefile only builds the Newlib-based SDK retained by the main tree.

SHELL := /bin/bash

ARCH ?= x86_64
NEUTRINO_RELEASE ?= 0
ifeq ($(NEUTRINO_RELEASE),1)
OBJ_DIR := build-release
NEWLIB_DEBUG_FLAGS :=
else
OBJ_DIR := build
NEWLIB_DEBUG_FLAGS := -g
endif
ifneq ($(ARCH),x86_64)
OBJ_DIR := $(OBJ_DIR)-$(ARCH)
endif
ifeq ($(ARCH),aarch64)
NEWLIB_TARGET := aarch64-elf
NEWLIB_TOOL_PREFIX := aarch64-linux-gnu-
NEWLIB_ARCH_FLAGS := -mno-outline-atomics
else ifeq ($(ARCH),x86_64)
NEWLIB_TARGET := x86_64-elf
NEWLIB_TOOL_PREFIX := x86_64-elf-
NEWLIB_ARCH_FLAGS := -m64 -mno-red-zone -mno-avx -mno-avx512f
else
$(error Unsupported userspace ARCH '$(ARCH)')
endif
DEPS_DIR := deps
NEWLIB_SOURCE_DIR ?= $(DEPS_DIR)/newlib-cygwin
NEWLIB_PORT_DIR := newlib-port
NEWLIB_BUILD_DIR := $(OBJ_DIR)/newlib-pie-build
NEWLIB_CONFIG_STAMP := $(NEWLIB_BUILD_DIR)/.neutrino-multithread-configured
NEWLIB_SYSROOT := $(OBJ_DIR)/newlib-pie-sysroot
NEWLIB_CC ?= $(NEWLIB_TOOL_PREFIX)gcc
NEWLIB_CXX ?= $(NEWLIB_TOOL_PREFIX)g++
NEWLIB_AR ?= $(NEWLIB_TOOL_PREFIX)ar
NEWLIB_RANLIB ?= $(NEWLIB_TOOL_PREFIX)ranlib
NEWLIB_JOBS ?= 4
NEWLIB_INCLUDE_DIR := $(NEWLIB_SYSROOT)/$(NEWLIB_TARGET)/include
NEWLIB_PLATFORM_INCLUDE_DIR := $(NEWLIB_SYSROOT)/include
NEWLIB_LIBRARY_DIR := $(NEWLIB_SYSROOT)/$(NEWLIB_TARGET)/lib
NEWLIB_LIBC := $(NEWLIB_LIBRARY_DIR)/libc.a
NEWLIB_LIBM := $(NEWLIB_LIBRARY_DIR)/libm.a
NEWLIB_LIBNEUTRINO := $(NEWLIB_LIBRARY_DIR)/libneutrino.a
NEWLIB_CRT0 := $(NEWLIB_LIBRARY_DIR)/crt0.o
NEWLIB_PLATFORM_HEADER_NAMES := arpa/inet.h dlfcn.h dirent.h netdb.h netinet/in.h netinet/tcp.h \
                               poll.h pthread.h sched.h semaphore.h stdatomic.h sys/ioctl.h \
                               sys/mman.h sys/poll.h sys/random.h sys/resource.h sys/socket.h sys/utsname.h \
                               neutrino/exception_context.h neutrino/error.h signal.h sys/ucontext.h time.h ucontext.h unistd.h
NEWLIB_PLATFORM_HEADERS := $(addprefix $(NEWLIB_PLATFORM_INCLUDE_DIR)/,$(NEWLIB_PLATFORM_HEADER_NAMES))
NEWLIB_PORT_OBJ_DIR := $(OBJ_DIR)/newlib-port
NEWLIB_PORT_OBJECTS := $(NEWLIB_PORT_OBJ_DIR)/start.o \
                       $(NEWLIB_PORT_OBJ_DIR)/syscalls.o \
                       $(NEWLIB_PORT_OBJ_DIR)/dirent.o \
                       $(NEWLIB_PORT_OBJ_DIR)/pthread.o \
                       $(NEWLIB_PORT_OBJ_DIR)/semaphore.o \
                       $(NEWLIB_PORT_OBJ_DIR)/posix_compat.o \
                       $(NEWLIB_PORT_OBJ_DIR)/dlfcn.o \
                       $(NEWLIB_PORT_OBJ_DIR)/socket.o \
                       $(NEWLIB_PORT_OBJ_DIR)/libc_optimizations.o \
                       $(NEWLIB_PORT_OBJ_DIR)/cxx_abi.o \
                       $(NEWLIB_PORT_OBJ_DIR)/malloc_locks.o
ifeq ($(ARCH),aarch64)
NEWLIB_PORT_OBJECTS := $(filter-out $(NEWLIB_PORT_OBJ_DIR)/libc_optimizations.o,$(NEWLIB_PORT_OBJECTS))
endif
NEWLIB_CFLAGS := -O2 $(NEWLIB_DEBUG_FLAGS) -ffreestanding -fno-builtin \
                 -fno-stack-protector -nostdlib $(NEWLIB_ARCH_FLAGS) -fPIE -D_POSIX_THREADS=200809L
NEWLIB_PORT_CFLAGS := $(NEWLIB_CFLAGS) -std=c11 -Wall -Wextra -Wpedantic \
                      -I$(NEWLIB_PORT_DIR)/include -I../shared/include \
                      -isystem $(NEWLIB_INCLUDE_DIR) -I$(NEWLIB_PORT_DIR)
NEWLIB_PORT_CXXFLAGS := $(filter-out -std=c11,$(NEWLIB_PORT_CFLAGS)) -std=c++17 \
                        -fno-gnu-unique \
                        -I../shared/include \
                        -I../../neutrino-packages/userspace-support
FFMPEG_SIBLING_SOURCE_DIR := $(abspath ../../neutrino-packages/ffmpeg/src)
FFMPEG_SOURCE_DIR ?= $(if $(wildcard $(FFMPEG_SIBLING_SOURCE_DIR)/configure),$(FFMPEG_SIBLING_SOURCE_DIR),$(DEPS_DIR)/ffmpeg)
FFMPEG_BUILD_DIR ?= $(OBJ_DIR)/ffmpeg-minimal
FFMPEG_THREAD_MODE ?= pthread
FFMPEG_ZLIB_DIR ?= $(abspath ../../neutrino-packages/zlib)
FFMPEG_ZLIB_ROOT ?= $(FFMPEG_ZLIB_DIR)/$(if $(filter x86_64,$(ARCH)),out,out-$(ARCH))

.PHONY: all clean newlib-crt newlib-sdk ffmpeg-zlib ffmpeg-configure ffmpeg-minimal

all: newlib-sdk

$(NEWLIB_SOURCE_DIR)/newlib/configure:
	@echo "Newlib not found at $(NEWLIB_SOURCE_DIR)." >&2
	@echo "Provide a Newlib checkout there before building the SDK." >&2
	@false

$(NEWLIB_CONFIG_STAMP): $(NEWLIB_SOURCE_DIR)/newlib/configure
	@mkdir -p $(NEWLIB_BUILD_DIR)
	cd $(NEWLIB_BUILD_DIR) && \
		$(abspath $(NEWLIB_SOURCE_DIR)/newlib/configure) \
			--host=$(NEWLIB_TARGET) \
			--prefix=/ \
			--disable-multilib \
			--disable-newlib-supplied-syscalls \
			--enable-newlib-multithread \
			--enable-newlib-retargetable-locking \
			--enable-newlib-io-c99-formats \
			--enable-newlib-io-long-long \
			--enable-newlib-register-fini \
			CC=$(NEWLIB_CC) AR=$(NEWLIB_AR) RANLIB=$(NEWLIB_RANLIB) \
			CFLAGS='-O2 $(NEWLIB_DEBUG_FLAGS) -ffreestanding -fno-stack-protector $(NEWLIB_ARCH_FLAGS) -fPIE'
	@touch $@

$(NEWLIB_BUILD_DIR)/Makefile: $(NEWLIB_CONFIG_STAMP)
	@test -f $@

$(NEWLIB_LIBC) $(NEWLIB_LIBM) &: $(NEWLIB_BUILD_DIR)/Makefile
	$(MAKE) -C $(NEWLIB_BUILD_DIR) -j$(NEWLIB_JOBS)
	@mkdir -p $(NEWLIB_SYSROOT)
	$(MAKE) -C $(NEWLIB_BUILD_DIR) DESTDIR=$(abspath $(NEWLIB_SYSROOT)) install

$(NEWLIB_PORT_OBJ_DIR)/crt0.o: $(NEWLIB_PORT_DIR)/crt0.S | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CC) $(NEWLIB_CFLAGS) -c $< -o $@

$(NEWLIB_PORT_OBJ_DIR)/start.o: $(NEWLIB_PORT_DIR)/start.c $(NEWLIB_LIBC) | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CC) $(NEWLIB_PORT_CFLAGS) -c $< -o $@

$(NEWLIB_PORT_OBJ_DIR)/syscalls.o: $(NEWLIB_PORT_DIR)/syscalls.c $(NEWLIB_PORT_DIR)/neutrino_syscall.h $(NEWLIB_PORT_DIR)/include/time.h $(NEWLIB_LIBC) | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CC) $(NEWLIB_PORT_CFLAGS) -c $< -o $@

$(NEWLIB_PORT_OBJ_DIR)/dirent.o: $(NEWLIB_PORT_DIR)/dirent.c $(NEWLIB_PORT_DIR)/neutrino_syscall.h $(NEWLIB_PORT_DIR)/include/dirent.h $(NEWLIB_LIBC) | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CC) $(NEWLIB_PORT_CFLAGS) -c $< -o $@

$(NEWLIB_PORT_OBJ_DIR)/pthread.o: $(NEWLIB_PORT_DIR)/pthread.c $(NEWLIB_PORT_DIR)/neutrino_syscall.h $(NEWLIB_PORT_DIR)/include/pthread.h $(NEWLIB_LIBC) | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CC) $(NEWLIB_PORT_CFLAGS) -c $< -o $@

$(NEWLIB_PORT_OBJ_DIR)/semaphore.o: $(NEWLIB_PORT_DIR)/semaphore.c $(NEWLIB_PORT_DIR)/neutrino_syscall.h $(NEWLIB_PORT_DIR)/include/semaphore.h $(NEWLIB_LIBC) | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CC) $(NEWLIB_PORT_CFLAGS) -c $< -o $@

$(NEWLIB_PORT_OBJ_DIR)/posix_compat.o: $(NEWLIB_PORT_DIR)/posix_compat.c $(NEWLIB_PORT_DIR)/neutrino_syscall.h $(NEWLIB_PORT_DIR)/include/sys/resource.h $(NEWLIB_PORT_DIR)/include/sys/utsname.h $(NEWLIB_LIBC) | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CC) $(NEWLIB_PORT_CFLAGS) -c $< -o $@

$(NEWLIB_PORT_OBJ_DIR)/dlfcn.o: $(NEWLIB_PORT_DIR)/dlfcn.c $(NEWLIB_PORT_DIR)/neutrino_syscall.h $(NEWLIB_PORT_DIR)/include/dlfcn.h $(NEWLIB_LIBC) | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CC) $(NEWLIB_PORT_CFLAGS) -c $< -o $@

$(NEWLIB_PORT_OBJ_DIR)/socket.o: $(NEWLIB_PORT_DIR)/socket.cpp $(NEWLIB_PORT_DIR)/socket_internal.h $(NEWLIB_LIBC) | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CXX) $(NEWLIB_PORT_CXXFLAGS) -c $< -o $@

$(NEWLIB_PORT_OBJ_DIR)/libc_optimizations.o: $(NEWLIB_PORT_DIR)/libc_optimizations.c $(NEWLIB_LIBC) | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CC) $(NEWLIB_PORT_CFLAGS) -c $< -o $@

$(NEWLIB_PORT_OBJ_DIR)/cxx_abi.o: $(NEWLIB_PORT_DIR)/cxx_abi.c $(NEWLIB_LIBC) | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CC) $(NEWLIB_PORT_CFLAGS) -c $< -o $@

$(NEWLIB_PORT_OBJ_DIR)/malloc_locks.o: $(NEWLIB_PORT_DIR)/malloc_locks.c $(NEWLIB_LIBC) | $(NEWLIB_PORT_OBJ_DIR)
	$(NEWLIB_CC) $(NEWLIB_PORT_CFLAGS) -c $< -o $@

$(NEWLIB_CRT0): $(NEWLIB_PORT_OBJ_DIR)/crt0.o $(NEWLIB_LIBC)
	@mkdir -p $(dir $@)
	cp $< $@

$(NEWLIB_LIBNEUTRINO): $(NEWLIB_PORT_OBJECTS) $(NEWLIB_LIBC)
	@mkdir -p $(dir $@)
	$(NEWLIB_AR) rcs $@ $(NEWLIB_PORT_OBJECTS)

$(NEWLIB_PLATFORM_INCLUDE_DIR)/%.h: $(NEWLIB_PORT_DIR)/include/%.h $(NEWLIB_LIBC)
	@mkdir -p $(dir $@)
	cp $< $@

$(NEWLIB_PLATFORM_INCLUDE_DIR)/neutrino/exception_context.h: ../shared/include/neutrino/exception_context.h $(NEWLIB_LIBC)
	@mkdir -p $(dir $@)
	cp $< $@

$(NEWLIB_PORT_OBJECTS): ../shared/include/neutrino/error.h $(NEWLIB_PORT_DIR)/neutrino_errno.h

$(NEWLIB_PLATFORM_INCLUDE_DIR)/neutrino/error.h: ../shared/include/neutrino/error.h $(NEWLIB_LIBC)
	@mkdir -p $(dir $@)
	cp $< $@

$(NEWLIB_PORT_OBJ_DIR):
	mkdir -p $@

newlib-crt: $(NEWLIB_CRT0) $(NEWLIB_LIBNEUTRINO) $(NEWLIB_PLATFORM_HEADERS) $(NEWLIB_LIBC) $(NEWLIB_LIBM)
newlib-sdk: newlib-crt

ffmpeg-zlib: newlib-sdk
	$(MAKE) -C $(FFMPEG_ZLIB_DIR) ARCH=$(ARCH)

ffmpeg-configure: newlib-sdk ffmpeg-zlib
	ARCH=$(ARCH) NEUTRINO_TARGET=$(NEWLIB_TARGET) NEUTRINO_SYSROOT=$(abspath $(NEWLIB_SYSROOT)) ZLIB_ROOT=$(FFMPEG_ZLIB_ROOT) bash $(NEWLIB_PORT_DIR)/configure-ffmpeg.sh \
		$(FFMPEG_SOURCE_DIR) $(FFMPEG_BUILD_DIR) $(FFMPEG_THREAD_MODE)

ffmpeg-minimal: ffmpeg-configure
	$(MAKE) -C $(FFMPEG_BUILD_DIR) ARCH=$(if $(filter x86_64,$(ARCH)),x86,$(ARCH)) -j$(NEWLIB_JOBS) ffmpeg

clean:
	rm -rf $(OBJ_DIR)
