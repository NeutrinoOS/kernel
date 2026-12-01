# Platform boundary

Neutrino is split into three dependency layers:

1. `arch/<architecture>/` contains architecture-specific implementations and
   may use privileged instructions and architecture register layouts.
2. `platform/` is the architecture-neutral selection and contract layer
   consumed by the rest of the kernel. Its implementations and layout-specific
   contract headers live below the selected `arch/` directory.
3. `kernel/`, `drivers/`, `fs/`, and `net/` contain the OS core and consume
   platform contracts instead of architecture headers where a contract exists.

x86_64 is the complete port; AArch64 is in bring-up. New architectures implement every
contract in this directory under their own `arch/<architecture>/platform/`
directory. The build selects only the requested architecture, so adding an
architecture does not compile another architecture's implementation by
accident.

Each port owns a `port.contract` manifest. It records the files that implement
that port's side of the boundary without imposing x86's internal layout on a
new architecture.

See `docs/architecture-porting.md` for the required port surface and remaining
semantic cleanup. `make check-architecture-boundary` prevents OS code from
adding direct architecture includes.
