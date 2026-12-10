// config.cpp
//
// Implements the three-pass configuration strategy recommended by the spec:
//   1. Build a string->string map of every key set to its default value.
//   2. If -f is given, read the file top-to-bottom, overwriting map entries
//      (last duplicate key in the file wins).
//   3. Overwrite the map with any command line switches (highest priority).
// Finally, convert the map into a strongly-typed Config struct, validating
// every value as we go. Any invalid key/switch or invalid value is a fatal
// error.

#include "config.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace {

[[noreturn]] void fatal_error(const std::string& msg) {
    std::cerr << "fatal error: " << msg << "\n";
    std::exit(1);
}

// Keys that may NOT appear in a configuration file (only on the CLI).
bool is_file_excluded_key(const std::string& key) {
    return key == "f" || key == "i" || key == "o";
}

// Parses a size string like "512K", "4M", "1234567", "2G" into bytes.
// No suffix = raw bytes. K/M/G = kibi/mebi/gibibytes (1024-based).
uint64_t parse_size(const std::string& raw, const std::string& switch_name) {
    if (raw.empty()) fatal_error("empty value for " + switch_name);

    char suffix = raw.back();
    std::string digits = raw;
    uint64_t multiplier = 1;

    if (suffix == 'K' || suffix == 'k') {
        multiplier = 1024ull;
        digits.pop_back();
    } else if (suffix == 'M' || suffix == 'm') {
        multiplier = 1024ull * 1024ull;
        digits.pop_back();
    } else if (suffix == 'G' || suffix == 'g') {
        multiplier = 1024ull * 1024ull * 1024ull;
        digits.pop_back();
    }

    if (digits.empty()) fatal_error("invalid numeric value for " + switch_name + ": " + raw);
    for (char c : digits) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            fatal_error("invalid numeric value for " + switch_name + ": " + raw);
        }
    }

    try {
        uint64_t value = std::stoull(digits);
        return value * multiplier;
    } catch (const std::exception&) {
        fatal_error("invalid numeric value for " + switch_name + ": " + raw);
    }
}

// Parses -hz style values, which use the same K/M/G suffix scheme.
uint64_t parse_hz(const std::string& raw) { return parse_size(raw, "hz"); }

OnOff parse_on_off(const std::string& raw, const std::string& switch_name) {
    if (raw == "on") return OnOff::On;
    if (raw == "off") return OnOff::Off;
    fatal_error("invalid value for " + switch_name + " (expected on/off): " + raw);
}

int parse_int(const std::string& raw, const std::string& switch_name) {
    try {
        size_t pos = 0;
        int value = std::stoi(raw, &pos);
        if (pos != raw.size()) throw std::invalid_argument("trailing chars");
        return value;
    } catch (const std::exception&) {
        fatal_error("invalid integer value for " + switch_name + ": " + raw);
    }
}

EvictionPolicy parse_eviction(const std::string& raw, const std::string& switch_name) {
    if (raw == "fifo") return EvictionPolicy::FIFO;
    if (raw == "lru") return EvictionPolicy::LRU;
    if (raw == "lfu") return EvictionPolicy::LFU;
    fatal_error("invalid eviction policy for " + switch_name + ": " + raw);
}

WritePolicy parse_write_policy(const std::string& raw, const std::string& switch_name) {
    if (raw == "wb") return WritePolicy::WriteBack;
    if (raw == "wt") return WritePolicy::WriteThrough;
    fatal_error("invalid write policy for " + switch_name + ": " + raw);
}

CoherencyProtocol parse_coherency(const std::string& raw) {
    if (raw == "none") return CoherencyProtocol::None;
    if (raw == "snoop") return CoherencyProtocol::Snoop;
    if (raw == "dir") return CoherencyProtocol::Dir;
    fatal_error("invalid coherency protocol: " + raw);
}

// Parses cache type strings: "dm", "fa", or "sa,<exponent>".
void parse_cache_type(const std::string& raw, const std::string& switch_name,
                       CacheType& type_out, int& ways_exp_out) {
    if (raw == "dm") {
        type_out = CacheType::DirectMapped;
        ways_exp_out = 0;
        return;
    }
    if (raw == "fa") {
        type_out = CacheType::FullyAssociative;
        ways_exp_out = 0;
        return;
    }
    if (raw.rfind("sa,", 0) == 0) {
        type_out = CacheType::SetAssociative;
        ways_exp_out = parse_int(raw.substr(3), switch_name);
        return;
    }
    fatal_error("invalid cache type for " + switch_name + ": " + raw);
}

// Strips a trailing '#'-to-end-of-line comment and surrounding whitespace.
std::string strip_comment_and_trim(const std::string& line) {
    std::string result = line;
    size_t hash_pos = result.find('#');
    if (hash_pos != std::string::npos) result = result.substr(0, hash_pos);

    size_t start = result.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = result.find_last_not_of(" \t\r\n");
    return result.substr(start, end - start + 1);
}

// Returns the default value map: every recognized key mapped to its
// default string representation, matching Table 2 in the spec.
std::map<std::string, std::string> default_map() {
    return {
        {"o", "-"},
        {"m", "on"},
        {"a", "on"},
        {"mem", "1M"},
        {"harts", "4"},
        {"hz", "100"},
        {"cL", "3"},
        {"c1", "dm"},
        {"c2", "sa,3"},
        {"c3", "fa"},
        {"cS1", "1K"},
        {"cS2", "2K"},
        {"cS3", "4K"},
        {"cB1", "4"},
        {"cB2", "5"},
        {"cB3", "6"},
        {"cW1", "wt"},
        {"cW2", "wt"},
        {"cW3", "wb"},
        {"cE1", "fifo"},
        {"cE2", "lru"},
        {"cE3", "lfu"},
        {"cC", "snoop"},
        {"bp", "64"},
        {"bpD", "0"},
        {"mmu", "on"},
        {"tlb", "8"},
        {"tlbE", "lru"},
    };
}

// All keys that are legal to set (used to validate CLI switches and file
// keys against a single source of truth).
bool is_known_key(const std::string& key) {
    if (key == "f" || key == "i") return true;
    auto defaults = default_map();
    return defaults.find(key) != defaults.end();
}

void apply_file(std::map<std::string, std::string>& values, const std::string& path) {
    std::ifstream file(path);
    if (!file.is_open()) fatal_error("could not open configuration file: " + path);

    std::string line;
    while (std::getline(file, line)) {
        std::string trimmed = strip_comment_and_trim(line);
        if (trimmed.empty()) continue; // whitespace-only or comment-only line

        std::istringstream iss(trimmed);
        std::string key, value_rest;
        iss >> key;
        std::getline(iss, value_rest);

        // Trim leading whitespace left over from the >> extraction, and
        // any trailing whitespace.
        size_t start = value_rest.find_first_not_of(" \t");
        if (start == std::string::npos) {
            fatal_error("missing value for key '" + key + "' in " + path);
        }
        size_t end = value_rest.find_last_not_of(" \t\r");
        std::string value = value_rest.substr(start, end - start + 1);

        if (is_file_excluded_key(key)) {
            fatal_error("key '" + key + "' is not allowed in a configuration file");
        }
        if (!is_known_key(key)) {
            fatal_error("unknown configuration key in file: " + key);
        }

        values[key] = value; // last duplicate wins, since we process top to bottom
    }
}

void apply_cli(std::map<std::string, std::string>& values, std::string& input_elf,
               int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.empty() || arg[0] != '-') {
            fatal_error("unexpected argument: " + arg);
        }
        std::string key = arg.substr(1);

        if (key == "f") {
            if (i + 1 >= argc) fatal_error("-f requires a value");
            apply_file(values, argv[++i]);
            continue;
        }
        if (key == "i") {
            if (i + 1 >= argc) fatal_error("-i requires a value");
            input_elf = argv[++i];
            continue;
        }
        if (!is_known_key(key)) {
            fatal_error("unknown switch: -" + key);
        }
        if (i + 1 >= argc) fatal_error("-" + key + " requires a value");
        values[key] = argv[++i];
    }
}

} // namespace

Config parse_args(int argc, char** argv) {
    std::map<std::string, std::string> values = default_map();
    std::string input_elf;

    apply_cli(values, input_elf, argc, argv);

    if (input_elf.empty()) {
        fatal_error("missing required switch -i (input ELF file)");
    }

    Config cfg;
    cfg.input_elf = input_elf;
    cfg.output_file = values.at("o");

    cfg.rv32m = parse_on_off(values.at("m"), "-m");
    cfg.rv32a = parse_on_off(values.at("a"), "-a");

    cfg.mem_bytes = parse_size(values.at("mem"), "-mem");
    cfg.harts = parse_int(values.at("harts"), "-harts");
    if (cfg.harts < 1 || cfg.harts > 16) fatal_error("-harts must be in 1..=16");

    cfg.hz = parse_hz(values.at("hz"));

    cfg.cache_levels = parse_int(values.at("cL"), "-cL");
    if (cfg.cache_levels < 0 || cfg.cache_levels > 3) fatal_error("-cL must be in 0..=3");

    parse_cache_type(values.at("c1"), "-c1", cfg.l1.type, cfg.l1.ways_exponent);
    parse_cache_type(values.at("c2"), "-c2", cfg.l2.type, cfg.l2.ways_exponent);
    parse_cache_type(values.at("c3"), "-c3", cfg.l3.type, cfg.l3.ways_exponent);

    cfg.l1.size_bytes = parse_size(values.at("cS1"), "-cS1");
    cfg.l2.size_bytes = parse_size(values.at("cS2"), "-cS2");
    cfg.l3.size_bytes = parse_size(values.at("cS3"), "-cS3");

    cfg.l1.block_size_exponent = parse_int(values.at("cB1"), "-cB1");
    cfg.l2.block_size_exponent = parse_int(values.at("cB2"), "-cB2");
    cfg.l3.block_size_exponent = parse_int(values.at("cB3"), "-cB3");

    cfg.l1.write_policy = parse_write_policy(values.at("cW1"), "-cW1");
    cfg.l2.write_policy = parse_write_policy(values.at("cW2"), "-cW2");
    cfg.l3.write_policy = parse_write_policy(values.at("cW3"), "-cW3");

    cfg.l1.eviction_policy = parse_eviction(values.at("cE1"), "-cE1");
    cfg.l2.eviction_policy = parse_eviction(values.at("cE2"), "-cE2");
    cfg.l3.eviction_policy = parse_eviction(values.at("cE3"), "-cE3");

    cfg.coherency = parse_coherency(values.at("cC"));

    cfg.bp_slots = parse_int(values.at("bp"), "-bp");
    if (cfg.bp_slots < 0) fatal_error("-bp must be >= 0");

    cfg.bp_default = parse_int(values.at("bpD"), "-bpD");
    if (cfg.bp_default < 0 || cfg.bp_default > 3) fatal_error("-bpD must be in 0..=3");

    cfg.mmu = parse_on_off(values.at("mmu"), "-mmu");

    cfg.tlb_slots = parse_int(values.at("tlb"), "-tlb");
    if (cfg.tlb_slots < 0) fatal_error("-tlb must be >= 0");

    cfg.tlb_eviction = parse_eviction(values.at("tlbE"), "-tlbE");

    return cfg;
}
