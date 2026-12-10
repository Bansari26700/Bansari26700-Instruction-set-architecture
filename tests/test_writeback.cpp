#include "writeback_stage.hpp"
#include "machine.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>
#include <sstream>

int main() {
    Config config{};
    config.harts = 2;
    config.mem_bytes = 4096;

    Machine machine(config);
    Hart& hart = machine.hart(0);
    WritebackStage writeback;

    machine.hart(1).park(Hart::ParkReason::Stopped);

    // Test 1: Normal register writeback.
    {
        Instruction wb{};
        wb.valid = true;
        wb.writes_rd = true;
        wb.rd = 5;
        wb.result = 100;

        hart.memory_writeback.current = wb;
        writeback.process(hart, machine);

        assert(hart.regs.read(5) == 100);

        std::cout << "Register writeback test passed!\n";
    }

    // Test 2: Register x0 must remain zero.
    {
        Instruction wb{};
        wb.valid = true;
        wb.writes_rd = true;
        wb.rd = 0;
        wb.result = 999;

        hart.memory_writeback.current = wb;
        writeback.process(hart, machine);

        assert(hart.regs.read(0) == 0);

        std::cout << "Hardwired x0 test passed!\n";
    }

    // Test 3: Store and branch instructions must not
    // modify destination registers.
    {
        hart.regs.write(5, 100);

        for (uint32_t inst : {0x00502023u, 0x00000063u}) {
            Instruction wb{};
            wb.valid = true;
            wb.inst = inst;
            wb.writes_rd = false;
            wb.rd = 5;
            wb.result = 999;

            hart.memory_writeback.current = wb;
            writeback.process(hart, machine);

            assert(hart.regs.read(5) == 100);
        }

        std::cout << "Store/branch protection test passed!\n";
    }

    // Test 4: LOAD commits the memory-stage result.
    {
        Instruction wb{};
        wb.valid = true;
        wb.inst = 0x00002303u;
        wb.writes_rd = true;
        wb.rd = 6;
        wb.result = 42;

        hart.memory_writeback.current = wb;
        writeback.process(hart, machine);

        assert(hart.regs.read(6) == 42);

        std::cout << "LOAD writeback test passed!\n";
    }

    // Test 5: Invalid instructions must not commit.
    {
        hart.regs.write(7, 123);

        Instruction wb{};
        wb.valid = false;
        wb.writes_rd = true;
        wb.rd = 7;
        wb.result = 999;

        hart.memory_writeback.current = wb;
        writeback.process(hart, machine);

        assert(hart.regs.read(7) == 123);

        std::cout << "Invalid instruction test passed!\n";
    }

    // Prepare a valid ECALL instruction.
    Instruction ecall{};
    ecall.valid = true;
    ecall.inst = 0x00000073u;
    ecall.writes_rd = false;

    // Test 6: Unknown syscall returns an error in a0.
    {
        hart.regs.write(17, 0xFFFF);
        hart.regs.write(10, 0);

        hart.memory_writeback.current = ecall;
        writeback.process(hart, machine);

        assert(hart.regs.read(10) == 0xDEADBEEFu);
        assert(!hart.exit_requested);

        std::cout << "Unknown syscall test passed!\n";
    }

    // Test 7: PUTCHAR reads the character from a0
    // and the syscall number from a7.
    {
        std::ostringstream captured_output;

        auto* original_output =
            std::cout.rdbuf(captured_output.rdbuf());

        hart.regs.write(17, 0x10);
        hart.regs.write(10, 'A');

        hart.memory_writeback.current = ecall;
        writeback.process(hart, machine);

        std::cout.rdbuf(original_output);

        assert(captured_output.str() == "A");

        std::cout << "PUTCHAR syscall test passed!\n";
    }

    // Test 8: GETCHAR returns the input character in a0.
    {
        std::istringstream simulated_input("Z");

        auto* original_input =
            std::cin.rdbuf(simulated_input.rdbuf());

        hart.regs.write(17, 0x11);
        hart.regs.write(10, 0);

        hart.memory_writeback.current = ecall;
        writeback.process(hart, machine);

        std::cin.rdbuf(original_input);

        assert(hart.regs.read(10) == 'Z');

        std::cout << "GETCHAR syscall test passed!\n";
    }
    // Test: GETCHAR returns -1 when no input is available.
{
    std::istringstream simulated_input("");

    auto* original_input =
        std::cin.rdbuf(simulated_input.rdbuf());

    hart.regs.write(17, 0x11);
    hart.regs.write(10, 0);

    hart.memory_writeback.current = ecall;
    writeback.process(hart, machine);

    std::cin.rdbuf(original_input);
    std::cin.clear();

    assert(hart.regs.read(10) == 0xFFFFFFFFu);

    std::cout << "GETCHAR empty input test passed!\n";
}

    // Test 9: EXIT obtains the exit code from a0.
    {
        hart.regs.write(17, 0x00);
        hart.regs.write(10, 42);

        hart.memory_writeback.current = ecall;
        writeback.process(hart, machine);

        assert(hart.exit_requested);
        assert(hart.exit_code == 42);

        std::cout << "EXIT syscall test passed!\n";
    }

    std::cout << "\nAll writeback and core syscall tests passed!\n";

    return 0;
}