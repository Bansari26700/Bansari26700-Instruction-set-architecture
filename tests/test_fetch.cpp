#include "machine.hpp"
#include <cassert>
#include <cstdint>
#include <iostream>

#include "config.hpp"
#include "fetch_stage.hpp"
#include "memory_seam.hpp"
#include "ram.hpp"
// Mock memory seam used to simulate an instruction page fault.
class PageFaultMemorySeam : public MemorySeam {
public:
LoadReservedResult load_reserved(
    Hart& hart,
    uint32_t address) override {

    (void)hart;
    (void)address;

    LoadReservedResult result;
    result.fault = MemoryFault::PageFault;
    return result;
}

StoreConditionalResult store_conditional(
    Hart& hart,
    uint32_t address,
    uint32_t value) override {

    (void)hart;
    (void)address;
    (void)value;

    StoreConditionalResult result;
    result.fault = MemoryFault::PageFault;
    return result;
}
    // Simulate an instruction page fault.
    InstructionReadResult read_instruction(
        uint32_t virtual_address) override {

        (void)virtual_address;

        return {0, MemoryFault::PageFault};
    }
    AtomicResult atomic_word(
        uint32_t,
        AtomicOp,
        uint32_t) override {
            
            AtomicResult result;
            result.fault = MemoryFault::PageFault;
            return result;
    }

    // Simulate a data read page fault.
    DataReadResult read_data(
        uint32_t virtual_address,
        uint32_t size_bytes) override {

        (void)virtual_address;
        (void)size_bytes;

        return {0, MemoryFault::PageFault};
    }

    // Simulate a data write page fault.
    MemoryFault write_data(
        uint32_t virtual_address,
        uint32_t size_bytes,
        uint32_t value) override {

        (void)virtual_address;
        (void)size_bytes;
        (void)value;

        return MemoryFault::PageFault;
    }
};

int main() {
    // Create a small amount of RAM.
    Ram ram(1024);

    // Store a RISC-V NOP instruction at address 0x100.
    ram.write_word(0x100, 0x00000013);

    // Create a HART and initialize its PC.
    Hart hart(0);
    hart.regs.set_pc(0x100);

    // Set up the Fetch stage and physical memory interface.
    Config config;
    FetchStage fetch(config);
    PhysicalMemorySeam memory(ram);

    // Fetch one instruction.
    FetchResult result = fetch.fetch(hart, memory);

    // Verify the fetch succeeded.
    assert(result == FetchResult::Success);

    // Verify the instruction was written to NEXT.
    assert(hart.fetch_decode.next.inst == 0x00000013);

    // Verify the PC advanced by four bytes.
    assert(hart.regs.pc() == 0x104);

    // Verify the HART is not parked.
    assert(!hart.parked);

   // Per project specification, instret counts
// successfully fetched instructions.
uint32_t instret = 0;
assert(hart.csr.read(0xC02, instret));
assert(instret == 1);

// The PC advanced, so the cycle counter
// should also increase to one.
uint32_t cycle_count = 0;
assert(hart.csr.read(0xC00, cycle_count));
assert(cycle_count == 1);

std::cout << "CSR fetch counter test passed!\n";

    // Test that an instruction page fault parks the HART.
    Hart fault_hart(1);
    fault_hart.regs.set_pc(0x200);

    FetchStage fault_fetch(config);
    PageFaultMemorySeam fault_memory;

    // Record the instruction counter before the fault.
    uint32_t before_count = 0;
    assert(fault_hart.csr.read(0xC02, before_count));

    // Attempt to fetch an instruction that causes a page fault.
    FetchResult fault_result =
        fault_fetch.fetch(fault_hart, fault_memory);

    // Fetch should report a page fault.
    assert(fault_result == FetchResult::PageFault);

    // The HART should be parked with the correct reason.
    assert(fault_hart.parked);
    assert(fault_hart.park_reason ==
           Hart::ParkReason::InstructionPageFault);

    // PC should not advance when the fetch fails.
    assert(fault_hart.regs.pc() == 0x200);

    // The instruction counter should not increase.
    uint32_t after_count = 0;
    assert(fault_hart.csr.read(0xC02, after_count));
    assert(after_count == before_count);

    // No valid instruction should be passed to Decode.
    assert(fault_hart.fetch_decode.next.inst == 0x00000013);

    std::cout << "Page fault test passed!" << std::endl;
    // Test the 2-bit branch predictor.
    Config bp_config;
    bp_config.bp_slots = 4;
    bp_config.bp_default = 0;
    
    FetchStage bp_fetch(bp_config);
    uint32_t branch_pc = 0x300;
    
    // A new branch should use the default history.
    assert(bp_fetch.predict(branch_pc) == 0);
    // Taken: 00 -> 01
    bp_fetch.update_prediction(branch_pc, true);
    assert(bp_fetch.predict(branch_pc) == 1);
    
    // Taken: 01 -> 11
    bp_fetch.update_prediction(branch_pc, true);
    assert(bp_fetch.predict(branch_pc) == 3);
    
    // Not taken: 11 -> 10
    bp_fetch.update_prediction(branch_pc, false);
    assert(bp_fetch.predict(branch_pc) == 2);
    
    // Not taken: 10 -> 00
    bp_fetch.update_prediction(branch_pc, false);
    assert(bp_fetch.predict(branch_pc) == 0);
    
    std::cout << "Branch prediction test passed!" << std::endl;
    // Test the two-phase pipeline register.
    Hart pipeline_hart(2);
    
    // Initially, the current instruction is a NOP.
    assert(pipeline_hart.fetch_decode.current.inst == 0x00000013);
    
    // Fetch writes an instruction into next.
    pipeline_hart.fetch_decode.next.inst = 0x00500093;
    
    // Current should remain unchanged before commit.
    assert(pipeline_hart.fetch_decode.current.inst == 0x00000013);
    
    // At the pipeline update boundary, next becomes current.
    pipeline_hart.fetch_decode.commit();
    
    assert(pipeline_hart.fetch_decode.current.inst == 0x00500093);
    
    // Test inserting a NOP bubble.
    
    pipeline_hart.fetch_decode.insert_bubble();
    pipeline_hart.fetch_decode.commit();
    
    assert(pipeline_hart.fetch_decode.current.inst == 0x00000013);
    
    
    std::cout << "Pipeline register test passed!" << std::endl;
    
    
    
    std::cout << "Fetch test passed!" << std::endl;
    
    
    // Test virtual memory with paging disabled (SATP = 0).
    Ram vm_ram(4096);

    // Store a RISC-V NOP at physical address 0x100.
    vm_ram.write_word(0x100, 0x00000013);

    // SATP = 0 means virtual address equals physical address.
    VirtualMemorySeam vm_memory(vm_ram, 0);

    InstructionReadResult vm_result =
        vm_memory.read_instruction(0x100);

    assert(vm_result.fault == MemoryFault::None);
    assert(vm_result.instruction == 0x00000013);

    std::cout << "Virtual memory bare-mode test passed!"
              << std::endl;
    
    // Test Sv32 virtual-to-physical address translation.
    Ram sv32_ram(16384);

    // Physical memory layout:
    // 0x1000: Root page table
    // 0x2000: Second-level page table
    // 0x3000: Instruction memory

    // Virtual address 0x4000 has VPN[1] = 0, VPN[0] = 4.
    // Root PTE points to the second-level table at 0x2000.
    sv32_ram.write_word(0x1000, (2u << 10) | 0x1u);

    // Leaf PTE maps virtual page 0x4000 to physical page 0x3000.
    // Flags: V=1, X=1, A=1.
    sv32_ram.write_word(
        0x2000 + 4 * 4,
        (3u << 10) | 0x49u
    );
    

    // Place a NOP instruction in physical RAM.
    sv32_ram.write_word(0x3000, 0x00000013);

    // Enable Sv32 paging, with root page table at 0x1000.
    uint32_t sv32_satp = 0x80000001u;

    VirtualMemorySeam sv32_memory(sv32_ram, sv32_satp);

    InstructionReadResult sv32_result =
        sv32_memory.read_instruction(0x4000);

    assert(sv32_result.fault == MemoryFault::None);
    assert(sv32_result.instruction == 0x00000013);

    std::cout << "Sv32 translation test passed!"
              << std::endl;
    
    // Test Sv32 instruction execute permissions.

    // Change the leaf PTE to a readable, non-executable page.
    // Flags: V=1, R=1, A=1, X=0.
    sv32_ram.write_word(
        0x2000 + 4 * 4,
        (3u << 10) | 0x43u
    );
    sv32_memory.flush_tlb();

    // Attempt to fetch from the non-executable page.
    InstructionReadResult permission_result =
        sv32_memory.read_instruction(0x4000);

    // The MMU must reject the instruction fetch.
    assert(permission_result.fault == MemoryFault::PageFault);

    std::cout << "Sv32 execute permission test passed!"
              << std::endl;
    
    // Test that a real MMU page fault parks the HART.
    Hart mmu_fault_hart(2);
    mmu_fault_hart.regs.set_pc(0x4000);

    // Invalidate the leaf page-table entry.
    sv32_ram.write_word(0x2000 + 4 * 4, 0);

    // Fetch using the actual Sv32 memory interface.
    FetchStage mmu_fault_fetch(config);

    FetchResult mmu_fault_result =
        mmu_fault_fetch.fetch(mmu_fault_hart, sv32_memory);

    // Fetch must report the page fault.
    assert(mmu_fault_result == FetchResult::PageFault);

    // The HART must be parked with the correct reason.
    assert(mmu_fault_hart.parked);
    assert(mmu_fault_hart.park_reason ==
           Hart::ParkReason::InstructionPageFault);

    // The PC must not advance after a failed fetch.
    assert(mmu_fault_hart.regs.pc() == 0x4000);

    std::cout << "MMU page fault parking test passed!"
              << std::endl;
    
    // Test restarting a parked HART.
    assert(mmu_fault_hart.parked);

    // Simulate restarting the HART.
    mmu_fault_hart.unpark();

    // Verify the HART is no longer parked.
    assert(!mmu_fault_hart.parked);

    // Verify the parking reason has been cleared.
    assert(mmu_fault_hart.park_reason ==
           Hart::ParkReason::None);

    std::cout << "HART restart test passed!"
              << std::endl;
    
    // Test Machine-level HART status and restart.
    Config machine_config;
    machine_config.harts = 4;

    Machine test_machine(machine_config);

    // Park HART 1.
    test_machine.hart(1).park(
        Hart::ParkReason::InstructionPageFault
    );

    // Verify that HART 1 is parked.
    assert(test_machine.hart_is_parked(1));

    // Restart HART 1 at address 0x500.
    assert(test_machine.start_hart(1, 0x500));

    // Verify that HART 1 is running again.
    assert(!test_machine.hart_is_parked(1));

    // Verify its program counter was updated.
    assert(test_machine.hart(1).regs.pc() == 0x500);

    // Invalid HART indices must be rejected.
    assert(!test_machine.start_hart(10, 0x500));
    assert(!test_machine.start_hart(-1, 0x500));

    std::cout << "Machine HART restart test passed!"
              << std::endl;

    // Test Fetch behavior during a load-use stall.
{
    Hart stall_hart(3);
    stall_hart.regs.set_pc(0x100u);

    // Keep a dependent instruction in Fetch/Decode.
    stall_hart.fetch_decode.current.inst = 0x00228333u;
    stall_hart.fetch_decode.next.inst = 0x00228333u;

    // Activate the stall.
    stall_hart.load_use_stall = true;

    FetchStage stall_fetch(config);

    const uint32_t old_pc = stall_hart.regs.pc();

    FetchResult stall_result =
        stall_fetch.fetch(stall_hart, memory);

    assert(stall_result == FetchResult::Success);

    // The PC must not advance.
    assert(stall_hart.regs.pc() == old_pc);

    // The dependent instruction must remain unchanged.
    assert(stall_hart.fetch_decode.current.inst == 0x00228333u);
    assert(stall_hart.fetch_decode.next.inst == 0x00228333u);

    std::cout << "Fetch stall test passed!\n";
}
    return 0;

}
