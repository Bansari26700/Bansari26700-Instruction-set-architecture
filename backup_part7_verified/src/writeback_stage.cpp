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
        static_cast<int32_t>(hart.regs.read(10));

    const uint32_t start_pc = hart.regs.read(11);
    const uint32_t argument = hart.regs.read(12);

    const bool success =
        machine.queue_hart_start(target_id, start_pc, argument);

    hart.regs.write(10, success ? 0 : SYS_ERROR);
    break;
}

case SYS_STOP_HART: {
    // a0 contains the target HART ID.
    const int target_id =
        static_cast<int32_t>(hart.regs.read(10));

    // Stop the requested HART.
    const bool success = machine.stop_hart(target_id);

    // Return 0 on success or a non-zero error.
    hart.regs.write(10, success ? 0 : SYS_ERROR);

    break;
}

    default:
        hart.regs.write(10, SYS_ERROR);
        break;
}
    } else {
        // Ordinary register writeback.
        if (wb.writes_rd && wb.rd != 0) {
            hart.regs.write(wb.rd, wb.result);
        }
    }

    // Count the retired instruction.
    hart.csr.retire_instruction();
}
