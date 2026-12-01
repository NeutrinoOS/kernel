# Neutrino Newlib port

This directory is the tracked Neutrino platform layer for Newlib. The upstream
checkout remains unmodified under `userspace/deps/newlib-cygwin`.

Run `make -C userspace newlib-sdk` to configure and build a static, multithreaded
Newlib plus the Neutrino startup and syscall objects. The resulting
sysroot contains `crt0.o`, `libneutrino.a`, `libc.a`, `libm.a`, and the
Neutrino platform headers under
`userspace/build/newlib-pie-sysroot`. Platform headers are kept in a separate
overlay include directory so rebuilding upstream Newlib cannot overwrite them.

For small C programs, `userspace/newlib-port/neutrino-cc` is a compiler driver
that supplies the required freestanding, PIE, startup, sysroot, and static
library arguments:

```sh
userspace/newlib-port/neutrino-cc program.c -o program.elf
```

Set `NEUTRINO_SYSROOT`, `NEUTRINO_TARGET`, or `NEUTRINO_CROSS_CC` to consume a
different built sysroot or cross compiler. The driver also supports ordinary
compile-only invocations such as `-c` and exposes its target sysroot through
`--print-sysroot`.

Production C programs in the sibling `neutrino-packages` projects are built
through this SDK and installed under their normal command names. For example,
`coreutils/src/ls.c` uses `opendir`, `readdir`, `printf`, and `closedir`
without including the raw Neutrino syscall interface. A package can ensure the
SDK exists with:

```sh
make -C ../neutrino/userspace newlib-sdk
```

The first milestone supports:

- C startup, initialization/finalization arrays, `exit`, `argc`, and `argv`
- standard input, output, and error descriptors
- sequential file reads and writes
- 64-bit seek, file/path metadata, positioned reads, and append/create flags
- POSIX-style directory iteration with `opendir`, `readdir`, `closedir`,
  `rewinddir`, `telldir`, and `seekdir`
- Newlib allocation over a bounded, demand-paged anonymous mapping
- wall-clock time, process identity, and entropy
- basic filesystem mutation, synchronization, and current-directory calls
- `nanosleep`, `sleep`, and `usleep`
- monotonic/realtime clocks, anonymous/private-file mappings, and page protection
- capability-gated writable/executable mappings after an explicit
  `neutrino_enable_write_execute()` process opt-in
- `getrlimit`/`setrlimit` for address-space, process-count, and descriptor
  limits, backed by Neutrino process limits
- pthread threads, mutexes, condition variables, once controls, and keys
- unnamed POSIX semaphores (`sem_init`, wait/try/timed-wait, post, and
  get-value); process-shared and named semaphores currently report `ENOSYS`
- runtime shared-object loading through `dlopen`, `dlsym`, `dlclose`, and
  `dlerror` (`/library/<name>` or a bare library name); up to 64 loaded
  objects and 63 direct dependencies per object, with image size bounded by
  the process virtual-memory limit rather than a loader file-size limit

Current ABI limitations:

- Neutrino passes a command argument string but not the executable path, so
  `argv[0]` is currently an empty string.
- Kernel failures are not structured error numbers, so several failures map to
  conservative `errno` values.
- `PROT_WRITE | PROT_EXEC` is rejected unless the process first calls
  `neutrino_enable_write_execute()` and its principal holds the
  `MemoryWriteExecute` capability.
- `O_TRUNC`, file-length changes, timed descriptor polling, and full terminal
  control remain unsupported.
- Compiler-generated ELF TLS is not loaded yet. Newlib reentrancy and pthread
  state use the kernel thread ID and explicit thread control records instead.
- `dlclose` validates a handle but retains the object mapping until process
  exit, preventing one thread from unmapping code another thread may still
  execute.
- The x86-64 `ucontext_t` and `SA_SIGINFO` declarations are available for
  exception-handler compatibility, but user signal delivery and the
  `getcontext`/`setcontext` context-switching APIs are not implemented yet.

## Migration direction

Ordinary command-line programs should prefer libc interfaces such as `stdio`,
`unistd`, `dirent`, and `time`; the converted production commands demonstrate
that layer. Raw syscalls remain private to `libneutrino.a`.

Hardware devices, graphical sessions, capability transfer, and other
Neutrino-specific facilities should eventually move behind focused public
headers under a `neutrino/` namespace. They should not be disguised as POSIX
interfaces where the semantics do not match. Existing programs can therefore
migrate incrementally: libc first for ordinary runtime services, then the
smaller Neutrino API only where an OS-specific feature is actually required.

## Minimal FFmpeg build

The build automatically uses the sibling checkout at
`../neutrino-packages/ffmpeg/src` when present, falling back to
`userspace/deps/ffmpeg`. Then run:

```sh
make -C userspace ffmpeg-minimal
```

This configures a static CLI with the file protocol, Matroska/WebM demuxing,
VP8/VP9 and PNG/JPEG/GIF/WebP decoding, and raw/null output. The target also
builds the sibling Neutrino zlib package required by PNG. Set
`FFMPEG_THREAD_MODE=threadless` for
the first single-thread bring-up; the default uses pthread frame workers. The
result is `userspace/build/ffmpeg-minimal/ffmpeg`.

## AArch64

Build with `make -C userspace ARCH=aarch64 newlib-sdk`. This uses the
`aarch64-linux-gnu-` compiler/binutils in freestanding mode to build the
`aarch64-elf` Newlib target. The independent sysroot is
`userspace/build-aarch64/newlib-pie-sysroot`; it does not replace the x86 SDK.

`ARCH=aarch64 userspace/newlib-port/neutrino-cc program.c -o program.elf`
selects that SDK and native SVC startup. Packages using `package.mk` or
`mixed-package.mk` can build with `ARCH=aarch64` and default to separate
`build-aarch64` and `out-aarch64` directories. Native PIE relocations and 4 KiB
ELF segment alignment are supported by the production loader. The x86 signal
context compatibility definitions have not been ported into a native AArch64
signal ABI; that remains outside the validated ARM userspace surface.


Cross builds can select ARM64 with `ARCH=aarch64`; its default compiler is
`aarch64-linux-gnu-gcc` and its SDK is `userspace/build-aarch64/newlib-pie-sysroot`.
The compiler driver removes Linux OS predefines and defines `__NEUTRINO__` so
third-party sources select Neutrino/Newlib interfaces. It also searches the
SDK library directory before the cross compiler's default library paths.

`write-cc-launcher.py` writes a compiler launcher with explicit architecture,
sysroot, target and compiler settings for CMake/configure projects. This lets
a later upstream build retain the same target without relying on the caller's
environment. Run `python3 tests/test_newlib_toolchain.py` from the repository
root to check OS macros and persisted target selection.
