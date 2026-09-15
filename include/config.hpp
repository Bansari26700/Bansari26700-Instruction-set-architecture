// config.hpp
//
// Defines the Config struct that holds every machine configuration value
// (RAM size, HART count, cache setup, TLB, branch predictor, etc.) along
// with the functions needed to parse those values from the command line
// and from a configuration file.
//
// Rubric mapping: "Command Line Arguments" + "Configuration File" +
// "Configuration Precedence" sections of the spec.

#pragma once

#include <cstdint>
#include <string>

// --- Enums for switches that take a fixed set of string values ---------

enum class OnOff { On, Off };

enum class CacheType { DirectMapped, SetAssociative, FullyAssociative };

enum class WritePolicy { WriteBack, WriteThrough };

enum class EvictionPolicy { FIFO, LRU, LFU };

enum class CoherencyProtocol { None, Snoop, Dir };

// Per-level cache configuration (L1, L2, L3 all share this shape).
struct CacheConfig {
    CacheType type = CacheType::DirectMapped;
    int ways_exponent = 0;          // only meaningful if type == SetAssociative
    uint64_t size_bytes = 0;        // -cS1/-cS2/-cS3
    int block_size_exponent = 0;    // -cB1/-cB2/-cB3 (block size = 2^exponent)
    WritePolicy write_policy = WritePolicy::WriteThrough;
    EvictionPolicy eviction_policy = EvictionPolicy::FIFO;
};

// The full machine configuration, built up in three passes:
//   1. defaults
//   2. overwritten by config file (-f), if given
//   3. overwritten by command line switches
struct Config {
    // Required / file I/O
    std::string input_elf;          // -i (required, fatal error if missing)
    std::string output_file = "-";  // -o

    // ISA extensions
    OnOff rv32m = OnOff::On;        // -m
    OnOff rv32a = OnOff::On;        // -a

    // Machine sizing
    uint64_t mem_bytes = 1ull * 1024 * 1024; // -mem, default 1M
    int harts = 4;                  // -harts, 1..=16
    uint64_t hz = 100;              // -hz

    // Cache
    int cache_levels = 3;           // -cL, 0..=3
    CacheConfig l1;                 // -c1/-cS1/-cB1/-cW1/-cE1
    CacheConfig l2;                 // -c2/-cS2/-cB2/-cW2/-cE2
    CacheConfig l3;                 // -c3/-cS3/-cB3/-cW3/-cE3
    CoherencyProtocol coherency = CoherencyProtocol::Snoop; // -cC

    // Branch prediction
    int bp_slots = 64;              // -bp, 0 disables
    int bp_default = 0;             // -bpD, 0..=3

    // MMU / TLB
    OnOff mmu = OnOff::On;          // -mmu
    int tlb_slots = 8;              // -tlb, 0 disables
    EvictionPolicy tlb_eviction = EvictionPolicy::LRU; // -tlbE
};

// Parses argc/argv into a Config, applying the precedence:
// command line > config file (-f) > defaults.
// Any invalid switch or invalid value is a fatal error (prints message,
// exits non-zero).
Config parse_args(int argc, char** argv);
