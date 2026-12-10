#include "writeback_stage.hpp"
#include <iostream>
#include <mutex>
#include <fcntl.h>
#include <unistd.h>

namespace {
    constexpr uint32_t ECALL_INSTRUCTION = 0x00000073u;
    std::streambuf* const original_stdin_buffer = std::cin.rdbuf();

    // System call numbers.
    constexpr uint32_t SYS_EXIT    = 0x00;
    constexpr uint32_t SYS_PUTCHAR = 0x10;
    constexpr uint32_t SYS_GETCHAR = 0x11;
    constexpr uint32_t SYS_START_HART = 0x20;
    constexpr uint32_t SYS_STOP_HART  = 0x21;
    constexpr uint32_t SYS_HART_STATUS = 0x22;

    constexpr uint32_t SYS_ERROR = 0xDEADBEEFu;
}


void WritebackStage::process(Hart& hart, Machine& machine) {
    const Instruction& wb = hart.memory_writeback.current;

    if (!wb.valid) {
        return;
    }

    if (wb.inst == ECALL_INSTRUCTION) {
        const uint32_t syscall_number = hart.regs.read(17);

      switch (syscall_number) {
    case SYS_EXIT:
        // a0 (x10) contains the requested exit code.
        hart.exit_code = static_cast<int32_t>(hart.regs.read(10));
        hart.exit_requested = true;
        break;

    case SYS_PUTCHAR: {
        // Output the lowest 8 bits of a0.
        const char character =
            static_cast<char>(hart.regs.read(10) & 0xFF);

        // Serialize output across HARTs.
        std::lock_guard<std::mutex> lock(machine.io_mutex());
        machine.output_stream().put(character);
        machine.output_stream().flush();
        break;
    }
    case SYS_GETCHAR: {
    // Serialize input across HARTs.
    std::lock_guard<std::mutex> lock(machine.io_mutex());

    uint32_t result = 0xFFFFFFFFu;
    unsigned char character = 0;
    // Handle simulated input used by unit tests.
if (std::cin.rdbuf() != original_stdin_buffer) {
    if (std::cin.rdbuf()->in_avail() > 0) {
        result = static_cast<uint8_t>(
            std::cin.rdbuf()->sbumpc()
        );
    }
}
    else {
    // Handle actual standard input.
    const int flags = fcntl(STDIN_FILENO, F_GETFL);
if (flags != -1 &&
    fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK) == 0) {
    const ssize_t count = read(STDIN_FILENO, &character, 1);

// Restore the original input flags.
fcntl(STDIN_FILENO, F_SETFL, flags);
if (count == 1) {
    result = character;
}
}
    }
    hart.regs.write(10, result);
    break;
}
case SYS_START_HART: {
    const int target_id =
    static_cast<int>(hart.regs.read(10));

const uint32_t satp = hart.regs.read(11);
const uint32_t start_pc = hart.regs.read(12);
const uint32_t argument = hart.regs.read(13);

    const bool success =
        machine.queue_hart_start(target_id, satp, start_pc, argument);

    hart.regs.write(10, success ? 1u : 0u);
    break;
}

case SYS_STOP_HART: {
    // Stop the calling HART.
    machine.stop_hart(static_cast<int>(hart.id));

    break;
}
case SYS_HART_STATUS: {
    const uint32_t target_id = hart.regs.read(10);

    // Return -1 if the requested HART does not exist.
    if (target_id >= static_cast<uint32_t>(machine.hart_count())) {
        hart.regs.write(10, 0xFFFFFFFFu);
        break;
    }

    const Hart& target = machine.hart(target_id);

    // A running HART returns 0.
    if (!target.parked) {
        hart.regs.write(10, 0);
        break;
    }

    uint32_t status = 1;

    switch (target.park_reason) {
        case Hart::ParkReason::Stopped:
            status = 1;
            break;

        case Hart::ParkReason::StorePageFault:
            status = 2;
            break;

        case Hart::ParkReason::LoadPageFault:
            status = 3;
            break;

        case Hart::ParkReason::InstructionPageFault:
            status = 4;
            break;

        case Hart::ParkReason::IllegalInstruction:
            status = 5;
            break;

        case Hart::ParkReason::InstructionAccessFault:
        case Hart::ParkReason::LoadAccessFault:
        case Hart::ParkReason::StoreAccessFault:
            status = 6;
            break;

        case Hart::ParkReason::None:
            status = 1;
            break;
    }

    hart.regs.write(10, status);
    break;
}

    default:
        hart.regs.write(10, SYS_ERROR);
        break;
}
     } else if ((wb.inst & 0xFE007FFFu) == 0x12000073u) {
    // SFENCE.VMA synchronizes address translations.
    const uint32_t next_pc = wb.pc + 4u;

    // Discard instructions fetched using old translations.
    hart.clear_pipeline();

    // Resume execution after SFENCE.VMA.
    hart.regs.set_pc(next_pc);

} else if ((wb.inst & 0x7Fu) == 0x73u) {

        // Extract CSR instruction fields.
        const uint32_t csr_num = (wb.inst >> 20) & 0xFFFu;
        const uint32_t funct3 = (wb.inst >> 12) & 0x7u;
        const uint32_t rs1 = (wb.inst >> 15) & 0x1Fu;
        const uint32_t rd = (wb.inst >> 7) & 0x1Fu;

        // Validate the CSR instruction.
        if (funct3 == 0u || funct3 == 4u) {
            hart.park(Hart::ParkReason::IllegalInstruction);
            return;
        }

        // Read the current CSR value.
        uint32_t old_value = 0;

        if (!hart.csr.read(csr_num, old_value)) {
            hart.park(Hart::ParkReason::IllegalInstruction);
            return;
        }

        // Immediate CSR instructions use zimm.
        // Register-based instructions use the latest register value.
        const uint32_t source =
            (funct3 >= 0x5u)
                ? rs1
                : hart.regs.read(rs1);

        uint32_t new_value = old_value;
        bool should_write = false;

        switch (funct3) {

            // CSRRW and CSRRWI
            case 0x1u:
            case 0x5u:
                new_value = source;
                should_write = true;
                break;

            // CSRRS and CSRRSI
            case 0x2u:
            case 0x6u:
                new_value = old_value | source;
                should_write = (rs1 != 0u);
                break;

            // CSRRC and CSRRCI
            case 0x3u:
            case 0x7u:
                new_value = old_value & ~source;
                should_write = (rs1 != 0u);
                break;

            default:
                hart.park(Hart::ParkReason::IllegalInstruction);
                return;
        }

        if (should_write) {

            // SATP remains zero when the MMU is disabled.
            if (csr_num == 0x180u && !machine.mmu_enabled()) {
                new_value = 0u;
            }

            // Reject writes to read-only or unknown CSRs.
            if (!hart.csr.write(csr_num, new_value)) {
                hart.park(Hart::ParkReason::IllegalInstruction);
                return;
            }
        }

        // Return the original CSR value to rd.
        if (rd != 0u) {
            hart.regs.write(rd, old_value);
        }
        // If SATP changed, discard instructions fetched
// using the previous address translation.
if (csr_num == 0x180u &&
    should_write &&
    old_value != new_value) {

    // Resume at the instruction immediately after the CSR.
    const uint32_t next_pc = wb.pc + 4u;

    hart.clear_pipeline();
    hart.regs.set_pc(next_pc);
}

    } else {
        // Ordinary register writeback.
        if (wb.writes_rd && wb.rd != 0) {
            hart.regs.write(wb.rd, wb.result);
        }
    }

}
