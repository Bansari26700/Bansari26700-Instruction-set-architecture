#include "machine.hpp"
#include "writeback_stage.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>

int main() {
    Config config;
    config.harts = 4;

    Machine machine(config);

    // Initially park HARTs 1, 2, and 3.
    for (int i = 1; i < machine.hart_count(); ++i) {
        machine.hart(i).park(Hart::ParkReason::Stopped);
    }

    // Test 1: Start a parked HART.
    assert(machine.queue_hart_start(1, 0x500, 42));

    // HART must remain parked before the falling edge.
    assert(machine.hart(1).parked);

    // Simulate the falling edge.
    machine.apply_pending_hart_starts();

    // Verify the HART starts with the correct state.
    assert(!machine.hart(1).parked);
    assert(machine.hart(1).regs.pc() == 0x500);
    assert(machine.hart(1).regs.read(10) == 42);

    std::cout << "HART start test passed!\n";

    // Test 2: Starting a running HART must fail.
    assert(!machine.queue_hart_start(1, 0x600, 99));

    std::cout << "Running HART rejection test passed!\n";

    // Test 3: Invalid HART IDs must fail.
    assert(!machine.queue_hart_start(-1, 0x600, 0));
    assert(!machine.queue_hart_start(10, 0x600, 0));

    std::cout << "Invalid HART ID test passed!\n";

    // Test 4: Stop and restart HART 1.
    machine.hart(1).park(Hart::ParkReason::Stopped);

    assert(machine.hart(1).parked);

    assert(machine.queue_hart_start(1, 0x700, 123));

    // HART remains parked until the falling edge.
    assert(machine.hart(1).parked);

    machine.apply_pending_hart_starts();

    assert(!machine.hart(1).parked);
    assert(machine.hart(1).regs.pc() == 0x700);
    assert(machine.hart(1).regs.read(10) == 123);

    std::cout << "HART restart test passed!\n";

    std::cout << "All HART bootstrapping tests passed!\n";
        // Test 5: START_HART syscall starts a parked HART.
    {
        Config syscall_config;
        syscall_config.harts = 3;

        Machine syscall_machine(syscall_config);
        Hart& caller = syscall_machine.hart(0);
        Hart& target = syscall_machine.hart(1);

        target.park(Hart::ParkReason::Stopped);

        // Prepare the ECALL instruction for writeback.
        caller.memory_writeback.current.valid = true;
        caller.memory_writeback.current.inst = 0x00000073u;

        // a7 = syscall number, a0 = target HART ID,
        // a1 = starting PC, a2 = argument.
        caller.regs.write(17, 0x20);
        caller.regs.write(10, 1);
        caller.regs.write(11, 0x800);
        caller.regs.write(12, 55);

        WritebackStage writeback;
        writeback.process(caller, syscall_machine);

        // The syscall should return success.
        assert(caller.regs.read(10) == 0);

        // The target must remain parked before the falling edge.
        assert(target.parked);

        // Apply queued starts at the falling edge.
        syscall_machine.apply_pending_hart_starts();

        assert(!target.parked);
        assert(target.regs.pc() == 0x800);
        assert(target.regs.read(10) == 55);

        std::cout << "START_HART syscall test passed!\n";
    }

    // Test 6: START_HART syscall rejects a running HART.
    {
        Config syscall_config;
        syscall_config.harts = 2;

        Machine syscall_machine(syscall_config);
        Hart& caller = syscall_machine.hart(0);

        caller.memory_writeback.current.valid = true;
        caller.memory_writeback.current.inst = 0x00000073u;

        caller.regs.write(17, 0x20);
        caller.regs.write(10, 1);
        caller.regs.write(11, 0x900);
        caller.regs.write(12, 77);

        WritebackStage writeback;
        writeback.process(caller, syscall_machine);

        // HART 1 is already running.
        assert(caller.regs.read(10) != 0);

        std::cout << "START_HART running target rejection passed!\n";
    }

    // Test 7: STOP_HART syscall parks the calling HART.
    {
        Config syscall_config;
        syscall_config.harts = 2;

        Machine syscall_machine(syscall_config);
        Hart& caller = syscall_machine.hart(0);

        caller.memory_writeback.current.valid = true;
        caller.memory_writeback.current.inst = 0x00000073u;

        // a7 = 0x21 means STOP_HART.
        caller.regs.write(17, 0x21);

        WritebackStage writeback;
        writeback.process(caller, syscall_machine);

        assert(caller.parked);
        assert(caller.park_reason == Hart::ParkReason::Stopped);
        assert(caller.regs.read(10) == 0);

        std::cout << "STOP_HART syscall test passed!\n";
    }

    // Test 8: STOP_HART rejects an already parked HART.
    {
        Config syscall_config;
        syscall_config.harts = 2;

        Machine syscall_machine(syscall_config);
        Hart& caller = syscall_machine.hart(0);

        caller.park(Hart::ParkReason::Stopped);

        caller.memory_writeback.current.valid = true;
        caller.memory_writeback.current.inst = 0x00000073u;
        caller.regs.write(17, 0x21);

        WritebackStage writeback;
        writeback.process(caller, syscall_machine);

        assert(caller.regs.read(10) != 0);

        std::cout << "STOP_HART dormant rejection test passed!\n";
    }

    return 0;
}