// csr.cpp
//
// Implements CsrFile::read/write by switching on the raw CSR number.
//
// mhartid is READ-ONLY, per course TA clarification (Daniel Joy,
// Discord, 9/4/26): the original write-up's CSR table listed it as RW,
// but the actual RISC-V spec it references defines mhartid as MRO
// (machine read-only), and the TA confirmed: "mhardit should just be
// read-only." All other CSRs match the write-up's table as originally
// given:
//
//   mhartid  0xF14  RO  (corrected per TA; write-up originally said RW)
//   satp     0x180  RW
//   cycle    0xC00  RO
//   cycleh   0xC80  RO
//   time     0xC01  RO
//   timeh    0xC81  RO
//   instret  0xC02  RO
//   instreth 0xC82  RO

#include "csr.hpp"

#include <chrono>

namespace {

constexpr uint32_t kMhartid = 0xF14;
constexpr uint32_t kSatp    = 0x180;
constexpr uint32_t kCycle   = 0xC00;
constexpr uint32_t kCycleH  = 0xC80;
constexpr uint32_t kTime    = 0xC01;
constexpr uint32_t kTimeH   = 0xC81;
constexpr uint32_t kInstret = 0xC02;
constexpr uint32_t kInstretH= 0xC82;

uint32_t low32(uint64_t v)  { return static_cast<uint32_t>(v & 0xFFFFFFFFu); }
uint32_t high32(uint64_t v) { return static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFu); }

} // namespace

uint64_t CsrFile::unix_time_now() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<seconds>(system_clock::now().time_since_epoch()).count());
}

bool CsrFile::read(uint32_t csr_num, uint32_t& out) const {
    switch (csr_num) {
        case kMhartid:  out = mhartid_;             return true;
        case kSatp:     out = satp_;                return true;
        case kCycle:    out = low32(cycle_);        return true;
        case kCycleH:   out = high32(cycle_);       return true;
        case kTime:     out = low32(unix_time_now()); return true;
        case kTimeH:    out = high32(unix_time_now());return true;
        case kInstret:  out = low32(instret_);      return true;
        case kInstretH: out = high32(instret_);     return true;
        default:        return false; // unrecognized CSR -> illegal instruction
    }
}

bool CsrFile::write(uint32_t csr_num, uint32_t value) {
    switch (csr_num) {
        case kSatp:     satp_ = value;    return true;
        // Read-only CSRs: recognized number, but writing is illegal.
        // mhartid is READ-ONLY per TA clarification (see file header).
        case kMhartid:
        case kCycle:
        case kCycleH:
        case kTime:
        case kTimeH:
        case kInstret:
        case kInstretH:
            return false;
        default:
            return false; // unrecognized CSR -> illegal instruction
    }
}
