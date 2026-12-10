# RISC-V Virtual Machine — Build and Execution Guide

## 1. Build Requirements

- C++20-compatible compiler
- GNU Make
- POSIX thread support (pthreads)
- Python 3 for ELF test generation and regression testing

The virtual machine does not require third-party C++ libraries.

## 2. Building the Project

Build the executable:

```bash
make
```

Remove generated build artifacts:

```bash
make clean
```

Perform a complete rebuild:

```bash
make clean && make
```

## 3. Running the Virtual Machine

Basic execution:

```bash
./riscv-vm -i program.elf
```

Multi-HART execution:

```bash
./riscv-vm -i program.elf -harts 2
```

Execution with virtual memory and three cache levels:

```bash
./riscv-vm -i program.elf -harts 2 -cL 3 -mmu on -tlb 8
```

Execution with write-back caches and directory-based coherence:

```bash
./riscv-vm -i program.elf -harts 2 -cL 3 -mmu on -cW1 wb -cW2 wb -cW3 wb -cC dir
```

## 4. Project Structure

- `src/`: Virtual machine implementation and pipeline stages.
- `include/`: Class declarations, interfaces, and data structures.
- `tests/`: Unit tests, ELF test programs, and test generators.
- `Makefile`: Compilation and testing targets.
- `BUILD.md`: Build, execution, and synchronization documentation.

## 5. Implemented Components

The project includes:

- RV32I, RV32M, and RV32A instruction processing.
- CSR instructions and counters.
- Five-stage instruction pipeline.
- Data forwarding and pipeline hazard handling.
- Branch prediction and misprediction recovery.
- Multi-HART execution and HART management system calls.
- Private L1 and L2 caches and shared L3 cache.
- Write-through and write-back cache policies.
- Direct-mapped, set-associative, and fully associative caches.
- FIFO, LRU, and LFU replacement policies.
- MESI cache states and coherence handling.
- Sv32 virtual memory translation and TLB management.
- FENCE and SFENCE.VMA instruction handling.
- Atomic memory operations and LR/SC reservations.
- GETCHAR, PUTCHAR, EXIT, START_HART, STOP_HART, and HART_STATUS system calls.

## 6. Synchronization and Lock Ordering

The implementation uses mutexes and barriers to coordinate shared resources and pipeline execution.

### Memory synchronization

The machine provides a shared `memory_mutex_`. Physical and virtual memory seam operations acquire the configured memory mutex through `std::unique_lock`.

Memory operations are synchronized at the memory seam, including atomic operations and reservation handling. This coarse-grained approach avoids requiring multiple nested cache-level locks within those operations.

### I/O synchronization

The machine provides an `io_mutex_`. System call I/O operations use `std::lock_guard` to synchronize access to input and output resources.

### Lock acquisition strategy

Memory and I/O synchronization are handled through separate mutexes. Operations should avoid acquiring these mutexes in conflicting orders or recursively acquiring the same non-recursive mutex.

### Pipeline synchronization

The pipeline clock uses rising-edge and falling-edge barriers to coordinate execution.

Pipeline workers use start and finish barriers to coordinate stage execution with the scheduler.

### Cache coherence

Cache coherence handling coordinates private HART caches and the shared cache hierarchy. Dirty-data propagation, cache invalidation, and ownership transitions are handled by the cache hierarchy implementation.

## 7. Testing

Run all unit tests:

```bash
make test
```

Run a clean build followed by all unit tests:

```bash
make clean && make && make test
```

Example ELF integration test:

```bash
printf 'XY' | ./riscv-vm -i tests/test_final_getchar.elf -harts 2 -cL 3 -mmu on
```

Expected standard output: `XY`

## 8. Validation Results

The project was validated using:

- 11 unit test suites.
- 130 final ELF regression checks before debugging cleanup.
- 8 representative ELF regression checks after debugging cleanup.
- Cache configurations from zero to three levels.
- MMU-enabled and MMU-disabled configurations.
- Write-through and write-back cache policies.
- Snooping and directory-based coherence configurations.
- Single-HART and multi-HART execution.

All recorded final regression checks passed.
