# BUILD.md

## Building

```
make        # builds ./riscv-vm
make clean  # removes build artifacts
```

Requires a C++20-capable compiler (for `std::barrier`) and pthreads.

## Project layout

```
include/config.hpp   Config struct + parse_args() declaration
src/config.cpp        CLI + config-file parsing, precedence handling
src/main.cpp           Entry point
```

More files will be added as each part of the project is implemented
(register file, RAM, pipeline stages, caches, MMU, etc.), each in its own
source file per the "Multiple Build Files" requirement.

## Lock ordering (required by spec, filled in as locking is added)

This section will document the fixed global lock acquisition order used
throughout the machine, per the "Always acquire locks in a fixed global
order" rule:

- Cache hierarchy: L1 -> L2 -> L3 -> RAM, outer to inner, never reversed.
- When locking by address (AMO ops, cache sets): ascending address/index
  order.
- Coherency bus (snooping): single global bus lock, at most one coherence
  transaction in flight at a time.
- Directory coherency: per-line locks instead of a global bus lock.
- STDOUT/STDIN: single lock per stream to prevent interleaved I/O.

(This section will be expanded with the exact mutex names and acquisition
sites once the cache/memory/pipeline code is written.)
