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
    // Test 9: START_HART syscall rejects invalid HART IDs.
{
    Config syscall_config;
    syscall_config.harts = 3;

    Machine syscall_machine(syscall_config);
    Hart& caller = syscall_machine.hart(0);

    caller.memory_writeback.current.valid = true;
    caller.memory_writeback.current.inst = 0x00000073u;

    caller.regs.write(17, 0x20);
    caller.regs.write(11, 0x800);
    caller.regs.write(12, 55);

    WritebackStage writeback;

    // Test negative HART ID.
    caller.regs.write(10, 0xFFFFFFFFu);
    writeback.process(caller, syscall_machine);

    assert(caller.regs.read(10) != 0);

    // Test out-of-range HART ID.
    caller.regs.write(10, 3);
    writeback.process(caller, syscall_machine);

    assert(caller.regs.read(10) != 0);

    std::cout
        << "START_HART invalid syscall ID test passed!\n";
}
// Test 10: Competing START_HART requests.
{
    Config syscall_config;
    syscall_config.harts = 3;

    Machine syscall_machine(syscall_config);

    Hart& caller0 = syscall_machine.hart(0);
    Hart& caller1 = syscall_machine.hart(1);
    Hart& target = syscall_machine.hart(2);

    target.park(Hart::ParkReason::Stopped);

    // Prepare HART 0's START_HART syscall.
    caller0.memory_writeback.current.valid = true;
    caller0.memory_writeback.current.inst = 0x00000073u;

    caller0.regs.write(17, 0x20);
    caller0.regs.write(10, 2);
    caller0.regs.write(11, 0x800);
    caller0.regs.write(12, 65);

    // Prepare HART 1's START_HART syscall.
    caller1.memory_writeback.current.valid = true;
    caller1.memory_writeback.current.inst = 0x00000073u;

    caller1.regs.write(17, 0x20);
    caller1.regs.write(10, 2);
    caller1.regs.write(11, 0x900);
    caller1.regs.write(12, 66);

    WritebackStage writeback;

    // Process requests in ascending HART-ID order.
    writeback.process(caller0, syscall_machine);
    writeback.process(caller1, syscall_machine);

    // First caller succeeds; second caller fails.
    assert(caller0.regs.read(10) == 0);
    assert(caller1.regs.read(10) != 0);

    // Target remains parked until activation.
    assert(target.parked);

    syscall_machine.apply_pending_hart_starts();

    // Only the first request should be applied.
    assert(!target.parked);
    assert(target.regs.pc() == 0x800);
    assert(target.regs.read(10) == 65);

    std::cout
        << "Competing START_HART return value test passed!\n";
}
// Test 11: Restart a HART after STOP_HART.
{
    Config syscall_config;
    syscall_config.harts = 2;

    Machine syscall_machine(syscall_config);

    Hart& caller = syscall_machine.hart(0);
    Hart& target = syscall_machine.hart(1);

    WritebackStage writeback;

    // HART 1 stops itself.
    target.memory_writeback.current.valid = true;
    target.memory_writeback.current.inst = 0x00000073u;

    target.regs.write(17, 0x21);
    target.regs.write(10, 1);

    writeback.process(target, syscall_machine);

    assert(target.parked);
    assert(target.regs.read(10) == 0);

    // HART 0 restarts HART 1.
    caller.memory_writeback.current.valid = true;
    caller.memory_writeback.current.inst = 0x00000073u;

    caller.regs.write(17, 0x20);
    caller.regs.write(10, 1);
    caller.regs.write(11, 0xA00);
    caller.regs.write(12, 123);

    writeback.process(caller, syscall_machine);

    assert(caller.regs.read(10) == 0);
    assert(target.parked);

    syscall_machine.apply_pending_hart_starts();

    // Verify the restarted architectural state.
    assert(!target.parked);
    assert(target.park_reason == Hart::ParkReason::None);
    assert(target.regs.pc() == 0xA00);
    assert(target.regs.read(10) == 123);

    // Verify that stale pipeline instructions are cleared.
    assert(!target.fetch_decode.current.valid);
    assert(!target.decode_execute.current.valid);
    assert(!target.execute_memory.current.valid);
    assert(!target.memory_writeback.current.valid);

    std::cout
        << "STOP_HART and restart syscall test passed!\n";
}
// Test 12: Stop another HART and validate error handling.
{
    Config config;
    config.harts = 3;

    Machine machine(config);

    // HART 2 begins dormant.
    machine.hart(2).park(Hart::ParkReason::Stopped);

    // Stop running HART 1.
    assert(machine.stop_hart(1));
    assert(machine.hart(1).parked);

    assert(machine.hart(1).park_reason ==
           Hart::ParkReason::Stopped);

    // Reject stopping an already dormant HART.
    assert(!machine.stop_hart(1));
    assert(!machine.stop_hart(2));

    // Reject invalid HART IDs.
    assert(!machine.stop_hart(-1));
    assert(!machine.stop_hart(3));

    // Verify HART 0 is unaffected.
    assert(!machine.hart(0).parked);

    // Restart the stopped HART.
    assert(machine.start_hart(1, 0x800, 42));

    assert(!machine.hart(1).parked);
    assert(machine.hart(1).regs.pc() == 0x800);
    assert(machine.hart(1).regs.read(10) == 42);

    std::cout
        << "Target HART stop and restart test passed!\n";
}
// Test 13: Cross-HART STOP_HART syscall.
{
    Config config;
    config.harts = 3;

    Machine machine(config);
    WritebackStage writeback;

    Hart& caller = machine.hart(0);
    Hart& target = machine.hart(1);

    // HART 2 is already dormant.
    machine.hart(2).park(Hart::ParkReason::Stopped);

    // Prepare an ECALL in HART 0's Writeback stage.
    caller.memory_writeback.current.valid = true;
    caller.memory_writeback.current.inst = 0x00000073u;

    // STOP_HART syscall number.
    caller.regs.write(17, 0x21);

    // Request stopping HART 1.
    caller.regs.write(10, 1);

    writeback.process(caller, machine);

    // Verify successful cross-HART stop.
    assert(caller.regs.read(10) == 0);
    assert(target.parked);
    assert(!caller.parked);

    // Attempt to stop the same HART again.
    caller.regs.write(10, 1);
    writeback.process(caller, machine);

    assert(caller.regs.read(10) != 0);

    // Attempt to stop a dormant HART.
    caller.regs.write(10, 2);
    writeback.process(caller, machine);

    assert(caller.regs.read(10) != 0);

    // Attempt to stop an out-of-range HART.
    caller.regs.write(10, 3);
    writeback.process(caller, machine);

    assert(caller.regs.read(10) != 0);

    // Attempt to stop a negative HART ID.
    caller.regs.write(10, 0xFFFFFFFFu);
    writeback.process(caller, machine);

    assert(caller.regs.read(10) != 0);

    // Verify the caller remains active.
    assert(!caller.parked);

    std::cout
        << "Cross-HART STOP_HART syscall test passed!\n";
}
    return 0;
}