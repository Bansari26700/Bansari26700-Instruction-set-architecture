### RISC-V Virtual Machine | Instruction Set Architecture

## Overview


A C++ implementation of a RISC-V virtual machine that models processor execution, pipelined instruction processing, multi-hart execution, and memory hierarchy behavior. The project explores how instruction set architecture, processor microarchitecture, and memory management work together in a simulated computing system.
Key Features
Component	Implementation
Instruction set	RV32I, RV32M, RV32A, Zicsr and Zicntr
Processor pipeline	Instruction fetch, decode, execute, memory and write-back
Multi-hart execution	Multiple hardware threads and hart-aware memory operations
Branch prediction	Branch prediction and misprediction recovery
Cache hierarchy	Configurable L1, L2 and L3 caches
Cache coherence	MESI protocol
Cache organization	Direct-mapped, set-associative and fully associative
Replacement policies	LRU, LFU and FIFO
Write policies	Write-back and write-through
Virtual memory	Sv32 address translation and MMU support
Atomic operations	Atomic memory operations and LR/SC reservations
Program loading	ELF executable loading


System Architecture
The following diagram illustrates the conceptual execution and memory architecture.
```mermaid
flowchart TD
    ELF[ELF Program] --> F[Instruction Fetch]
    F --> D[Decode]
    D --> E[Execute]
    E --> M[Memory Stage]
    M --> W[Write Back]
    W --> R[Register File]
    BP[Branch Predictor] --> F
    E --> BP
    F --> MMU[MMU / Sv32 Translation]
    M --> MMU
    MMU --> L1[L1 Cache]
    L1 --> L2[L2 Cache]
    L2 --> L3[L3 Cache]
    L3 --> RAM[Physical Memory]
```
Technical Highlights
- Implemented processor execution and memory access behavior for a 32-bit RISC-V architecture.
- Modeled cache hits, misses, dirty evictions, write-back propagation and configurable replacement policies.
- Supported multi-hart memory consistency through cache coherence and atomic memory operations.
- Implemented virtual-to-physical address translation using Sv32.
- Developed automated tests for branch recovery, cache behavior, virtual memory and hart-level operations.
Project Structure
.
├── include/           # C++ headers and component interfaces
├── src/               # Virtual machine implementation
├── tests/             # Test programs and validation code
├── Makefile           # Build configuration
├── BUILD.md           # Build instructions
└── README.md          # Project documentation
Getting Started
Prerequisites
- C++ compiler (GCC or Clang)
- GNU Make
- Git
- Python 3 (for test-generation scripts)
- A RISC-V toolchain if rebuilding test executables requires one
Clone and Build
git clone https://github.com/Bansari26700/Bansari26700-Instruction-set-architecture.git
cd Bansari26700-Instruction-set-architecture
make
Refer to BUILD.md and Makefile for the supported build targets, compiler requirements and execution instructions.
Testing and Validation
The project includes tests covering:
- Branch prediction and misprediction recovery
- Cache hits, misses and dirty-line eviction
- Multi-level cache consistency and write-back propagation
- Cache replacement and write policies
- Virtual memory translation and cache-enabled memory access
- Atomic operations and multi-hart execution
- Hart-level system calls
Technologies and Concepts
Languages and tools: C++, Python, Make, Git

Computer architecture: RISC-V ISA, processor pipelines, branch prediction, cache coherence, memory hierarchy, virtual memory, MMU, atomic operations and parallel execution.
Academic Context
Developed as part of graduate-level computer systems and architecture coursework at the University of Tennessee, Knoxville. The project demonstrates practical implementation and testing of fundamental computer architecture concepts.
