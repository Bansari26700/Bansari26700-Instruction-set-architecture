#include "memory_stage.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>
#include "execute_stage.hpp"
#include "decode_stage.hpp"
#include "atomic_memory.hpp"
#include <thread>
#include <vector>
#include "cache_hierarchy.hpp"

int main() {
    // Test cache integration with PhysicalMemorySeam.
{
    Config config;
    config.l1.type = CacheType::DirectMapped;
    config.l1.size_bytes = 1024;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2.type = CacheType::SetAssociative;
    config.l2.size_bytes = 2048;
    config.l2.block_size_exponent = 5;
    config.l2.ways_exponent = 2;
    config.l2.write_policy = WritePolicy::WriteBack;

    config.l3.type = CacheType::FullyAssociative;
    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;
    config.l3.write_policy = WritePolicy::WriteBack;

    Ram test_ram(8192);
    CacheHierarchy hierarchy(config, test_ram);
    PhysicalMemorySeam test_memory(test_ram);

    test_memory.set_cache_hierarchy(hierarchy);

    // Test writing a value through the memory interface.
    assert(
        test_memory.write_data(0x100, 4, 0x12345678u)
        == MemoryFault::None
    );

    // Test reading the value through the cache.
    DataReadResult result = test_memory.read_data(0x100, 4);

    assert(result.fault == MemoryFault::None);
    assert(result.value == 0x12345678u);

    std::cout << "Cache-enabled memory integration test passed!\n";

    // The previous read ensures the address is cached.
    // Save the current RAM value.
    const uint32_t old_ram_value = test_ram.read_word(0x100);

    // Write a new value to the cached address.
    assert(
        test_memory.write_data(0x100, 4, 0xAABBCCDDu)
        == MemoryFault::None
    );

    // The cache should return the updated value.
    DataReadResult updated_read = test_memory.read_data(0x100, 4);

    assert(updated_read.fault == MemoryFault::None);
    assert(updated_read.value == 0xAABBCCDDu);

    // Write-back should delay the RAM update.
    assert(test_ram.read_word(0x100) == old_ram_value);

    std::cout << "Cache-enabled write-back test passed!\n";
    // Verify that LR.W reads the latest cached value.
    Config atomic_config;
    atomic_config.harts = 1;
    atomic_config.mem_bytes = 8192;
    
    Machine atomic_machine(atomic_config);
    AtomicMemory coordinator(atomic_machine);
    
    CacheHierarchy atomic_cache(
        config,
        atomic_machine.ram()
    );
    
    PhysicalMemorySeam atomic_seam(
        atomic_machine.ram(),
        coordinator
    );
    
    atomic_seam.set_cache_hierarchy(atomic_cache);
    // Load the initial value into the cache.
    atomic_machine.ram().write_word(0x200, 10);
    
    DataReadResult cached_read =
    atomic_seam.read_data(0x200, 4);
    
    assert(cached_read.fault == MemoryFault::None);
    assert(cached_read.value == 10);
    
    // Update the cached value without immediately updating RAM.
    assert(
        atomic_seam.write_data(0x200, 4, 25)
        == MemoryFault::None
    );
    
    assert(atomic_machine.ram().read_word(0x200) == 10);
    
    // LR.W must observe the updated cached value.
    
    LoadReservedResult lr_result =
    atomic_seam.load_reserved(atomic_machine.hart(0), 0x200);
    
    assert(lr_result.fault == MemoryFault::None);
    assert(lr_result.value == 25);
    
    std::cout << "Cache-enabled LR.W test passed!\n";
    // Test successful SC.W with the cache enabled.
    StoreConditionalResult sc_result =
    atomic_seam.store_conditional(
        atomic_machine.hart(0),
        0x200,
        50
    );
    assert(sc_result.fault == MemoryFault::None);
    assert(sc_result.success);
    
    // Read the updated value through the cache.
    DataReadResult after_sc =
    atomic_seam.read_data(0x200, 4);
    
    assert(after_sc.fault == MemoryFault::None);
    assert(after_sc.value == 50);
    
    // Write-back should keep the original RAM value unchanged.
    assert(atomic_machine.ram().read_word(0x200) == 10);
    
    // SC.W must clear the HART's reservation.
    assert(!atomic_machine.hart(0).reservation_valid);
    
    std::cout << "Cache-enabled SC.W test passed!\n";
    // Test AMOADD.W with dirty cached data.
    // The cached value is currently 50, while RAM still contains 10.
    AtomicResult amo_result = atomic_seam.atomic_word(
        0x200,
        AtomicOp::Add,
        15
    );
    
    // AMOADD.W should return the original cached value.
    assert(amo_result.fault == MemoryFault::None);
    assert(amo_result.old_value == 50);
    
    // The new value should be 50 + 15 = 65.
    DataReadResult after_amo =
    atomic_seam.read_data(0x200, 4);
    
    assert(after_amo.fault == MemoryFault::None);
    assert(after_amo.value == 65);
    
    // Write-back should still delay the RAM update.
    assert(atomic_machine.ram().read_word(0x200) == 10);
    std::cout << "Cache-enabled AMOADD.W test passed!\n";
    // Test reservation invalidation with cache enabled.
    // Create a new reservation.
    LoadReservedResult second_lr =
    atomic_seam.load_reserved(atomic_machine.hart(0), 0x200);
    
    assert(second_lr.fault == MemoryFault::None);
    assert(second_lr.value == 65);
    assert(atomic_machine.hart(0).reservation_valid);
    
    // An ordinary store should invalidate the reservation.
    assert(
        atomic_seam.write_data(0x200, 4, 100)
        == MemoryFault::None
    );
    
    assert(!atomic_machine.hart(0).reservation_valid);
    
    // SC.W must fail because the reservation was invalidated.
    StoreConditionalResult failed_sc =
    atomic_seam.store_conditional(
        atomic_machine.hart(0),
        0x200,
        200
    );
    
    assert(failed_sc.fault == MemoryFault::None);
    assert(!failed_sc.success);
    
    // The failed SC.W must not overwrite the stored value.
    DataReadResult final_read =
    atomic_seam.read_data(0x200, 4);
    
    assert(final_read.fault == MemoryFault::None);
    assert(final_read.value == 100);
    
    std::cout << "Cache-enabled reservation invalidation test passed!\n";
    // Test cache-enabled virtual memory in bare mode.
    VirtualMemorySeam virtual_seam(atomic_machine.ram(), 0);
    virtual_seam.set_cache_hierarchy(atomic_cache);
    
    // Read the existing cached value through virtual memory.
    DataReadResult virtual_read =
    virtual_seam.read_data(0x200, 4);
    
    assert(virtual_read.fault == MemoryFault::None);
    assert(virtual_read.value == 100);
    
    // Write a new value through virtual memory.
    assert(
        virtual_seam.write_data(0x200, 4, 150)
        == MemoryFault::None
    );
    
    // Verify the updated value is visible through the cache.
    DataReadResult updated_virtual_read =
    virtual_seam.read_data(0x200, 4);
    
    assert(updated_virtual_read.fault == MemoryFault::None);
    assert(updated_virtual_read.value == 150);
    
    // Physical memory should still contain the old value
    // because the cache uses WriteBack.
    assert(atomic_machine.ram().read_word(0x200) == 10);
    
    std::cout << "Cache-enabled virtual memory test passed!\n";
    // Test cache-enabled Sv32 virtual memory translation.
    {
        Config sv32_config = config;
        sv32_config.mem_bytes = 16384;
        
        Ram sv32_ram(16384);
        
        // Root page table at physical address 0x1000.
        sv32_ram.write_word(
            0x1000,
            (2u << 10) | 0x1u
        );
        
        // Map virtual 0x4000 to physical 0x3000.
        
        sv32_ram.write_word(
            0x2000 + 4 * 4,
            (3u << 10) | 0xC7u
        );
        
        // Initialize physical memory.
        sv32_ram.write_word(0x3000, 42);
        CacheHierarchy sv32_cache(sv32_config, sv32_ram);
        
        VirtualMemorySeam sv32_memory(
            sv32_ram,
            0x80000001u
        );
        
        sv32_memory.set_cache_hierarchy(sv32_cache);
        
        
        // A translated address should initially miss in L1.
        std::cout << "Configured cache levels: "
          << sv32_config.cache_levels << std::endl;

std::cout << "Actual Sv32 memory delay: "
          << sv32_memory.memory_access_delay(
                 0, 0x4000, 4, false
             )
          << std::endl;
// All three enabled cache levels are expected to miss.
assert(
    sv32_memory.memory_access_delay(0, 0x4000, 4, false)
    == 6
);

std::cout << "Sv32 multi-level cache miss delay test passed!\n";
// Read through Sv32 translation and the cache.
        DataReadResult sv32_read =
        sv32_memory.read_data(0x4000, 4);
        
        assert(sv32_read.fault == MemoryFault::None);
        assert(sv32_read.value == 42);
        
        // Write through the translated virtual address.
        assert(
            sv32_memory.write_data(0x4000, 4, 99)
            == MemoryFault::None
        );
        
        // Read the updated value through the cache.
        DataReadResult sv32_updated =
        sv32_memory.read_data(0x4000, 4);
        
        assert(sv32_updated.fault == MemoryFault::None);
        assert(sv32_updated.value == 99);
        
        // WriteBack should leave RAM unchanged for now.
        assert(sv32_ram.read_word(0x3000) == 42);
        // Verify that virtual LR.W reads dirty cached data.
        Config lr_config = sv32_config;
        lr_config.harts = 1;
        
        Machine lr_machine(lr_config);
        AtomicMemory lr_coordinator(lr_machine);
        
        // Configure Sv32 page tables.
        lr_machine.ram().write_word(
            0x1000,
            (2u << 10) | 0x1u
        );
        
        lr_machine.ram().write_word(
            0x2000 + 4 * 4,
            (3u << 10) | 0xC7u
        );
        
        lr_machine.ram().write_word(0x3000, 42);
        CacheHierarchy lr_cache(lr_config, lr_machine.ram());
        
        VirtualMemorySeam lr_memory(
            lr_machine.ram(),
            0x80000001u,
            lr_coordinator
        );
        
        lr_memory.set_cache_hierarchy(lr_cache);
        
        // Load the original value into the cache.
        DataReadResult initial_lr_read =
        lr_memory.read_data(0x4000, 4);
        
        assert(initial_lr_read.fault == MemoryFault::None);
        assert(initial_lr_read.value == 42);
        
        // Update the cached value without updating RAM.
        assert(
            lr_memory.write_data(0x4000, 4, 75)
            == MemoryFault::None
        );
        
        assert(lr_machine.ram().read_word(0x3000) == 42);
        
        // LR.W should read 75 from the cache, not 42 from RAM.
        LoadReservedResult cached_virtual_lr =
        lr_memory.load_reserved(
            lr_machine.hart(0),
            0x4000
        );
        
        assert(cached_virtual_lr.fault == MemoryFault::None);
        assert(cached_virtual_lr.value == 75);
        
        // Reservation must use the translated physical address.
        assert(lr_machine.hart(0).reservation_valid);
        assert(lr_machine.hart(0).reservation_address == 0x3000);
        
        std::cout << "Cache-enabled virtual LR.W test passed!\n";
        // Verify that virtual SC.W writes through the cache.
        StoreConditionalResult cached_virtual_sc =
        lr_memory.store_conditional(
            lr_machine.hart(0),
            0x4000,
            125
        );
        
        // SC.W should succeed because LR.W established a reservation.
        assert(cached_virtual_sc.fault == MemoryFault::None);
        assert(cached_virtual_sc.success);
        
        // SC.W must clear the HART's reservation.
        assert(!lr_machine.hart(0).reservation_valid);
        
        // The updated value should be visible through the cache.
        DataReadResult after_virtual_sc =
        lr_memory.read_data(0x4000, 4);
        
        assert(after_virtual_sc.fault == MemoryFault::None);
        assert(after_virtual_sc.value == 125);
        
        // With write-back caching, RAM should still hold the old value.
        assert(lr_machine.ram().read_word(0x3000) == 42);
        
        // A second SC.W without a new LR.W must fail.
        StoreConditionalResult repeated_virtual_sc =
        lr_memory.store_conditional(
            lr_machine.hart(0),
            0x4000,
            200
        );
        
        assert(repeated_virtual_sc.fault == MemoryFault::None);
        assert(!repeated_virtual_sc.success);
        
        // The failed SC.W must not change the cached value.
        DataReadResult after_failed_sc =
        lr_memory.read_data(0x4000, 4);
        
        assert(after_failed_sc.fault == MemoryFault::None);
        assert(after_failed_sc.value == 125);
        
        std::cout << "Cache-enabled virtual SC.W test passed!\n";
        // Verify that virtual AMOADD.W reads and updates cached data.
        AtomicResult cached_virtual_amo =
        lr_memory.atomic_word(
            0x4000,
            AtomicOp::Add,
            25
        );
        
        // AMOADD.W should return the previous value (125).
        assert(cached_virtual_amo.fault == MemoryFault::None);
        assert(cached_virtual_amo.old_value == 125);
        
        // The new cached value should be 125 + 25 = 150.
        DataReadResult after_virtual_amo =
        lr_memory.read_data(0x4000, 4);
        
        assert(after_virtual_amo.fault == MemoryFault::None);
        assert(after_virtual_amo.value == 150);
        
        // Write-back caching should leave RAM unchanged for now.
        assert(lr_machine.ram().read_word(0x3000) == 42);
        
        std::cout << "Cache-enabled virtual AMOADD.W test passed!\n";
        std::cout
        << "Cache-enabled Sv32 translation test passed!\n";
    }
}
// Test TLB caching and disabled TLB behavior.
{
    Ram tlb_ram(16384);

    // Root page table at 0x1000.
    tlb_ram.write_word(
        0x1000,
        (2u << 10) | 0x1u
    );

    // Map virtual 0x4000 to physical 0x3000.
    tlb_ram.write_word(
        0x2000 + 4 * 4,
        (3u << 10) | 0xC7u
    );

    tlb_ram.write_word(0x3000, 42);

    VirtualMemorySeam tlb_memory(
        tlb_ram,
        0x80000001u
    );

    tlb_memory.configure_tlb(2);

    // First access performs a page-table walk.
    DataReadResult first =
        tlb_memory.read_data(0x4000, 4);

    assert(first.fault == MemoryFault::None);
    assert(first.value == 42);

    // Invalidate the PTE without flushing the TLB.
    tlb_ram.write_word(
        0x2000 + 4 * 4,
        0
    );

    // The cached translation should still work.
    DataReadResult cached =
        tlb_memory.read_data(0x4000, 4);

    assert(cached.fault == MemoryFault::None);
    assert(cached.value == 42);

    // Flush the TLB and verify the invalid PTE is detected.
    tlb_memory.flush_tlb();

    DataReadResult after_flush =
        tlb_memory.read_data(0x4000, 4);

    assert(after_flush.fault == MemoryFault::PageFault);

    // Disable TLB caching.
    tlb_memory.configure_tlb(0);

    // Restore the valid PTE.
    tlb_ram.write_word(
        0x2000 + 4 * 4,
        (3u << 10) | 0xC7u
    );

    DataReadResult uncached =
        tlb_memory.read_data(0x4000, 4);

    assert(uncached.fault == MemoryFault::None);
    assert(uncached.value == 42);

    // Change the PTE again. With TLB disabled,
    // the next access must see the change immediately.
    tlb_ram.write_word(
        0x2000 + 4 * 4,
        0
    );

    DataReadResult uncached_fault =
        tlb_memory.read_data(0x4000, 4);

    assert(uncached_fault.fault == MemoryFault::PageFault);

    std::cout
        << "TLB caching, flush, and -tlb 0 tests passed!\n";
}
// Test FIFO TLB eviction.
{
    Ram ram(32768);

    // Root page table at 0x1000.
    ram.write_word(0x1000, (2u << 10) | 0x1u);

    // Map three virtual pages to three physical pages.
    ram.write_word(0x2000 + 4 * 4, (3u << 10) | 0xC7u);
    ram.write_word(0x2000 + 5 * 4, (4u << 10) | 0xC7u);
    ram.write_word(0x2000 + 6 * 4, (5u << 10) | 0xC7u);

    ram.write_word(0x3000, 11);
    ram.write_word(0x4000, 22);
    ram.write_word(0x5000, 33);

    VirtualMemorySeam memory(ram, 0x80000001u);
    memory.configure_tlb(2, EvictionPolicy::FIFO);

    // Fill both TLB slots.
    assert(memory.read_data(0x4000, 4).value == 11);
    assert(memory.read_data(0x5000, 4).value == 22);

    // Access the first page again.
    assert(memory.read_data(0x4000, 4).value == 11);

    // Insert a third page, evicting the oldest entry.
    assert(memory.read_data(0x6000, 4).value == 33);

    // Invalidate the first page's PTE.
    ram.write_word(0x2000 + 4 * 4, 0);

    // FIFO evicted the first page, so a new page-table
    // walk must detect its invalid PTE.
    DataReadResult result = memory.read_data(0x4000, 4);

    assert(result.fault == MemoryFault::PageFault);

    std::cout << "FIFO TLB eviction test passed!\n";
}
// Test LRU TLB eviction.
{
    Ram ram(32768);

    // Root page table at 0x1000.
    ram.write_word(0x1000, (2u << 10) | 0x1u);

    // Map three virtual pages to physical pages.
    ram.write_word(0x2000 + 4 * 4, (3u << 10) | 0xC7u);
    ram.write_word(0x2000 + 5 * 4, (4u << 10) | 0xC7u);
    ram.write_word(0x2000 + 6 * 4, (5u << 10) | 0xC7u);

    ram.write_word(0x3000, 11);
    ram.write_word(0x4000, 22);
    ram.write_word(0x5000, 33);

    VirtualMemorySeam memory(ram, 0x80000001u);
    memory.configure_tlb(2, EvictionPolicy::LRU);

    // Fill the TLB with pages A and B.
    assert(memory.read_data(0x4000, 4).value == 11);
    assert(memory.read_data(0x5000, 4).value == 22);

    // Access A again, making B least recently used.
    assert(memory.read_data(0x4000, 4).value == 11);

    // Insert C. LRU should evict B.
    assert(memory.read_data(0x6000, 4).value == 33);

    // Invalidate both page-table entries.
    ram.write_word(0x2000 + 4 * 4, 0);
    ram.write_word(0x2000 + 5 * 4, 0);

    // A should still be cached.
    DataReadResult cached_a =
        memory.read_data(0x4000, 4);

    assert(cached_a.fault == MemoryFault::None);
    assert(cached_a.value == 11);

    // B was evicted, so its invalid PTE must be detected.
    DataReadResult evicted_b =
        memory.read_data(0x5000, 4);

    assert(evicted_b.fault == MemoryFault::PageFault);

    std::cout << "LRU TLB eviction test passed!\n";
}
// Test LFU TLB eviction.
{
    Ram ram(32768);

    // Root page table at 0x1000.
    ram.write_word(0x1000, (2u << 10) | 0x1u);

    // Map three virtual pages to physical pages.
    ram.write_word(0x2000 + 4 * 4, (3u << 10) | 0xC7u);
    ram.write_word(0x2000 + 5 * 4, (4u << 10) | 0xC7u);
    ram.write_word(0x2000 + 6 * 4, (5u << 10) | 0xC7u);

    ram.write_word(0x3000, 11);
    ram.write_word(0x4000, 22);
    ram.write_word(0x5000, 33);

    VirtualMemorySeam memory(ram, 0x80000001u);
    memory.configure_tlb(2, EvictionPolicy::LFU);

    // Load page A and access it multiple times.
    assert(memory.read_data(0x4000, 4).value == 11);
    assert(memory.read_data(0x4000, 4).value == 11);
    assert(memory.read_data(0x4000, 4).value == 11);

    // Load page B once.
    assert(memory.read_data(0x5000, 4).value == 22);

    // Insert page C. LFU should evict B.
    assert(memory.read_data(0x6000, 4).value == 33);

    // Invalidate the PTEs for A and B.
    ram.write_word(0x2000 + 4 * 4, 0);
    ram.write_word(0x2000 + 5 * 4, 0);

    // A should remain cached because it was used more often.
    DataReadResult cached_a =
        memory.read_data(0x4000, 4);

    assert(cached_a.fault == MemoryFault::None);
    assert(cached_a.value == 11);

    // B should have been evicted.
    DataReadResult evicted_b =
        memory.read_data(0x5000, 4);

    assert(evicted_b.fault == MemoryFault::PageFault);

    std::cout << "LFU TLB eviction test passed!\n";
}
    Hart hart(0);
    Ram ram(1024);

    PhysicalMemorySeam memory(ram);
    MemoryStage memory_stage;

    // Store the value 42 at memory address 0x100.
    ram.write_word(0x100, 42);

    // Simulate LW x5, 0(x1) entering Memory.
    Instruction& load = hart.execute_memory.current;
    load.valid = true;
    load.inst = 0x0000A283u;
    load.rd = 5;
    load.writes_rd = true;

    // Execute already calculated the address.
    load.result = 0x100;

    // Run the Memory stage.
    memory_stage.process(hart, memory);

    // Check that the loaded value is correct.
    assert(hart.memory_writeback.next.result == 42);
    assert(hart.memory_writeback.next.rd == 5);

    std::cout << "LW memory test passed!\n";
    // Test forwarding a loaded value from MEM/WB to Execute.
{
    // Move the loaded value (42) into MEM/WB.current.
    hart.memory_writeback.commit();

    // Dependent instruction: ADD x6, x5, x2
    Instruction& add = hart.decode_execute.current;
    add.valid = true;
    add.inst = 0x00228333u;
    add.rs1 = 5;
    add.rs2 = 2;
    add.uses_rs1 = true;
    add.uses_rs2 = true;
    add.left = 0;
    add.right = 10;
    add.aluop = static_cast<uint8_t>(AluOp::Add);

    ExecuteStage execute_stage;
    assert(execute_stage.execute(hart) == ExecuteResult::Success);

    // Loaded value 42 + 10 = 52.
    assert(hart.execute_memory.next.result == 52);

    std::cout << "LW to ADD forwarding test passed!\n";
}
// Test resuming a dependent instruction after a stall.
{
    Hart test_hart(1);
    Ram test_ram(1024);
    MemoryStage test_memory;
    ExecuteStage test_execute;

    test_ram.write_word(0x100, 42);

    // Load instruction has reached EX/MEM.
    Instruction& load = test_hart.execute_memory.current;
    load.valid = true;
    load.inst = 0x0000A283u; // LW x5, 0(x1)
    load.rd = 5;
    load.writes_rd = true;
    load.result = 0x100;

    // The dependent ADD is waiting in Fetch/Decode.
    test_hart.fetch_decode.current.inst = 0x00228333u;

    // Simulate the stall.
    test_hart.load_use_stall = true;
    test_hart.decode_execute.insert_bubble();
    
    // Keep the load in EX/MEM while testing the stalled instruction.
    test_hart.execute_memory.next = test_hart.execute_memory.current;
    test_hart.commit_pipeline();

    assert(test_hart.fetch_decode.current.inst == 0x00228333u);
    assert(test_hart.decode_execute.current.inst == 0x00000013u);

    // Complete the load in Memory.
    PhysicalMemorySeam test_seam(test_ram);
    test_memory.process(test_hart, test_seam);
    test_hart.memory_writeback.commit();

    // Release the stall.
    test_hart.load_use_stall = false;

    // Prepare the dependent ADD for Execute.
    Instruction& add = test_hart.decode_execute.current;
    add.valid = true;
    add.inst = 0x00228333u;
    add.rs1 = 5;
    add.rs2 = 2;
    add.uses_rs1 = true;
    add.uses_rs2 = true;
    add.left = 0;
    add.right = 10;
    add.aluop = static_cast<uint8_t>(AluOp::Add);

    assert(test_execute.execute(test_hart) == ExecuteResult::Success);
    std::cout << "MEM/WB loaded value: "
          << test_hart.memory_writeback.current.result << std::endl;
    std::cout << "MEM/WB rd: "
          << static_cast<int>(test_hart.memory_writeback.current.rd)
          << std::endl;
    std::cout << "MEM/WB writes_rd: "
          << test_hart.memory_writeback.current.writes_rd << std::endl;
    std::cout << "Actual ADD result: "
          << test_hart.execute_memory.next.result << std::endl;
    assert(test_hart.execute_memory.next.result == 52);

    std::cout << "Load-use resume test passed!\n";
}
// Test SW (Store Word).
{
    Hart store_hart(2);
    Ram store_ram(1024);
    MemoryStage store_memory;

    // SW x2, 0(x1): store 123 at address 0x100.
    Instruction& store = store_hart.execute_memory.current;
    store.valid = true;
    store.inst = 0x0020A023u;
    store.result = 0x100;
    store.strval = 123;
    PhysicalMemorySeam store_seam(store_ram);
    store_memory.process(store_hart, store_seam);

    assert(store_ram.read_word(0x100) == 123);

    std::cout << "SW memory test passed!\n";
}
// Test Writeback: save the completed result to register x5.
{
    Hart wb_hart(3);

    // Simulate an instruction that produced x5 = 42.
    Instruction& wb = wb_hart.memory_writeback.current;
    wb.valid = true;
    wb.rd = 5;
    wb.writes_rd = true;
    wb.result = 42;

    // Writeback stage.
    if (wb.valid && wb.writes_rd && wb.rd != 0) {
        wb_hart.regs.write(wb.rd, wb.result);
    }

    // Verify register x5 contains 42.
    assert(wb_hart.regs.read(5) == 42);

    // Verify x0 remains zero.
    assert(wb_hart.regs.read(0) == 0);

    std::cout << "Writeback test passed!\n";
}

// Test AMOADD.W atomic memory operation.
{
    Ram atomic_ram(1024);
    PhysicalMemorySeam atomic_memory(atomic_ram);

    // Initialize memory at address 0x100.
    atomic_ram.write_word(0x100, 10);

    // Atomically add 5.
    AtomicResult result = atomic_memory.atomic_word(
        0x100,
        AtomicOp::Add,
        5
    );

    // AMOADD.W returns the original value.
    assert(result.fault == MemoryFault::None);
    assert(result.old_value == 10);

    // Memory should now contain 15.
    assert(atomic_ram.read_word(0x100) == 15);

    std::cout << "AMOADD.W test passed!\n";
}

// Test reservation invalidation after an atomic write.
{
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    PhysicalMemorySeam memory(
        machine.ram(),
        coordinator
    );

    // Simulate HART 0 having an LR.W reservation.
    machine.hart(0).reservation_valid = true;
    machine.hart(0).reservation_address = 0x100;

    machine.ram().write_word(0x100, 10);

    // HART 1 performs an atomic write to the same address.
    AtomicResult result = memory.atomic_word(
        0x100,
        AtomicOp::Add,
        5
    );

    assert(result.fault == MemoryFault::None);
    assert(result.old_value == 10);
    assert(machine.ram().read_word(0x100) == 15);

    // The overlapping reservation must be invalidated.
    assert(!machine.hart(0).reservation_valid);

    std::cout << "Atomic reservation invalidation test passed!\n";
}
// Test LR.W and SC.W success.
{
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    PhysicalMemorySeam memory(
        machine.ram(),
        coordinator
    );

    Hart& hart = machine.hart(0);

    machine.ram().write_word(0x100, 10);

    // LR.W reads the value and creates a reservation.
    LoadReservedResult lr = memory.load_reserved(
        hart,
        0x100
    );

    assert(lr.fault == MemoryFault::None);
    assert(lr.value == 10);
    assert(hart.reservation_valid);
    assert(hart.reservation_address == 0x100);

    // SC.W succeeds because the reservation is valid.
    StoreConditionalResult sc = memory.store_conditional(
        hart,
        0x100,
        25
    );

    assert(sc.fault == MemoryFault::None);
    assert(sc.success);
    assert(machine.ram().read_word(0x100) == 25);
    assert(!hart.reservation_valid);

    std::cout << "LR.W / SC.W success test passed!\n";
}
// Test SC.W failure after another HART writes.
{
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    PhysicalMemorySeam memory(
        machine.ram(),
        coordinator
    );

    Hart& hart0 = machine.hart(0);

    machine.ram().write_word(0x100, 10);

    // HART 0 establishes a reservation.
    LoadReservedResult lr = memory.load_reserved(
        hart0,
        0x100
    );

    assert(lr.fault == MemoryFault::None);
    assert(lr.value == 10);
    assert(hart0.reservation_valid);

    // Simulate HART 1 writing to the same address.
    MemoryFault write_fault = memory.write_data(
        0x100,
        4,
        50
    );

    assert(write_fault == MemoryFault::None);

    // HART 0's reservation should be invalidated.
    assert(!hart0.reservation_valid);

    // HART 0 attempts SC.W.
    StoreConditionalResult sc = memory.store_conditional(
        hart0,
        0x100,
        25
    );

    // SC.W must fail without changing memory.
    assert(sc.fault == MemoryFault::None);
    assert(!sc.success);
    assert(machine.ram().read_word(0x100) == 50);

    std::cout << "LR.W / SC.W failure test passed!\n";
}
// Test LR.W through the Memory stage.
{
    Config cfg;
    cfg.harts = 1;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);
    PhysicalMemorySeam memory(machine.ram(), coordinator);

    Hart& hart = machine.hart(0);
    MemoryStage memory_stage;

    machine.ram().write_word(0x100, 42);

    // LR.W instruction:
    // opcode = 0x2F, funct3 = 0x2, funct5 = 0x02
    Instruction instruction;
    instruction.valid = true;
    instruction.inst = (0x02u << 27) | (0x2u << 12) | 0x2Fu;
    instruction.result = 0x100;

    hart.execute_memory.current = instruction;

    memory_stage.process(hart, memory);

    assert(hart.memory_writeback.next.valid);
    assert(hart.memory_writeback.next.result == 42);
    assert(hart.reservation_valid);
    assert(hart.reservation_address == 0x100);

    std::cout << "LR.W pipeline test passed!\n";
}
// Test SC.W through the Memory stage.
{
    Config cfg;
    cfg.harts = 1;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);
    PhysicalMemorySeam memory(machine.ram(), coordinator);

    Hart& hart = machine.hart(0);
    MemoryStage memory_stage;

    machine.ram().write_word(0x100, 10);

    // Establish a reservation using LR.W.
    LoadReservedResult lr = memory.load_reserved(hart, 0x100);

    assert(lr.fault == MemoryFault::None);
    assert(hart.reservation_valid);

    // SC.W instruction: funct5 = 0x03, funct3 = 0x02.
    Instruction instruction;
    instruction.valid = true;
    instruction.inst = (0x03u << 27) | (0x2u << 12) | 0x2Fu;
    instruction.result = 0x100;
    instruction.strval = 25;

    hart.execute_memory.current = instruction;

    // SC.W should succeed.
    memory_stage.process(hart, memory);

    assert(hart.memory_writeback.next.valid);
    assert(hart.memory_writeback.next.result == 0);
    assert(machine.ram().read_word(0x100) == 25);
    assert(!hart.reservation_valid);

    std::cout << "SC.W pipeline success test passed!\n";

    // Attempt SC.W again without a new LR.W.
    hart.execute_memory.current = instruction;

    memory_stage.process(hart, memory);

    // SC.W should fail and leave memory unchanged.
    assert(hart.memory_writeback.next.valid);
    assert(hart.memory_writeback.next.result == 1);
    assert(machine.ram().read_word(0x100) == 25);

    std::cout << "SC.W pipeline failure test passed!\n";
}
// Test AMOADD.W through the Memory stage.
{
    Config cfg;
    cfg.harts = 1;
    cfg.mem_bytes = 1024;
    cfg.cache_levels = 1;
    cfg.l1.type = CacheType::DirectMapped;
    cfg.l1.size_bytes = 1024;
    cfg.l1.block_size_exponent = 4;
    cfg.l1.write_policy = WritePolicy::WriteBack;
    // L2 configuration
cfg.l2.type = CacheType::SetAssociative;
cfg.l2.size_bytes = 2048;
cfg.l2.block_size_exponent = 5;
cfg.l2.ways_exponent = 2;
cfg.l2.write_policy = WritePolicy::WriteBack;

// L3 configuration
cfg.l3.type = CacheType::FullyAssociative;
cfg.l3.size_bytes = 4096;
cfg.l3.block_size_exponent = 6;
cfg.l3.write_policy = WritePolicy::WriteBack;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    PhysicalMemorySeam memory(
        machine.ram(),
        coordinator
    );

    Hart& hart = machine.hart(0);
    MemoryStage memory_stage;

    // Initial memory value.
    machine.ram().write_word(0x100, 10);

    // AMOADD.W instruction:
    // funct5 = 0x00, funct3 = 0x02, opcode = 0x2F
    Instruction instruction;
    instruction.valid = true;
    instruction.inst = (0x00u << 27) | (0x2u << 12) | 0x2Fu;

    // Memory address and value to add.
    instruction.result = 0x100;
    instruction.strval = 5;

    hart.execute_memory.current = instruction;

    memory_stage.process(hart, memory);

    // AMOADD.W returns the old memory value.
    assert(hart.memory_writeback.next.valid);
    assert(hart.memory_writeback.next.result == 10);

    // Memory should contain 10 + 5 = 15.
    assert(machine.ram().read_word(0x100) == 15);

    std::cout << "AMOADD.W pipeline test passed!\n";
}
// Test the remaining RV32A AMO operations.
{
    Config cfg;
    cfg.harts = 1;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);
    PhysicalMemorySeam memory(machine.ram(), coordinator);

    Hart& hart = machine.hart(0);
    MemoryStage memory_stage;

    struct AmoTestCase {
        uint32_t funct5;
        uint32_t initial;
        uint32_t operand;
        uint32_t expected;
    };

    const AmoTestCase cases[] = {
        {0x01u, 10u, 5u, 5u},          // AMOSWAP.W
        {0x04u, 10u, 5u, 15u},         // AMOXOR.W
        {0x0Cu, 10u, 5u, 0u},          // AMOAND.W
        {0x08u, 10u, 5u, 15u},         // AMOOR.W
        {0x10u, 10u, 5u, 5u},          // AMOMIN.W
        {0x14u, 10u, 5u, 10u},         // AMOMAX.W
        {0x18u, 10u, 5u, 5u},          // AMOMINU.W
        {0x1Cu, 10u, 5u, 10u}          // AMOMAXU.W
    };

    for (const auto& test : cases) {
        machine.ram().write_word(0x100, test.initial);

        Instruction instruction;
        instruction.valid = true;
        instruction.inst =
            (test.funct5 << 27) |
            (0x2u << 12) |
            0x2Fu;

        instruction.result = 0x100;
        instruction.strval = test.operand;

        hart.execute_memory.current = instruction;

        memory_stage.process(hart, memory);

        // AMOs return the original memory value.
        assert(hart.memory_writeback.next.valid);
        assert(hart.memory_writeback.next.result == test.initial);

        // Verify the new memory value.
        assert(machine.ram().read_word(0x100) == test.expected);
    }

    std::cout << "All remaining AMO pipeline tests passed!\n";
}
// Test signed versus unsigned AMO comparisons.
{
    Ram ram(1024);
    PhysicalMemorySeam memory(ram);

    // Signed minimum: -1 is smaller than 5.
    ram.write_word(0x100, 0xFFFFFFFFu);

    AtomicResult signed_result = memory.atomic_word(
        0x100,
        AtomicOp::Min,
        5
    );

    assert(signed_result.fault == MemoryFault::None);
    assert(signed_result.old_value == 0xFFFFFFFFu);
    assert(ram.read_word(0x100) == 0xFFFFFFFFu);

    // Unsigned minimum: 5 is smaller than 0xFFFFFFFF.
    ram.write_word(0x100, 0xFFFFFFFFu);

    AtomicResult unsigned_result = memory.atomic_word(
        0x100,
        AtomicOp::MinU,
        5
    );

    assert(unsigned_result.fault == MemoryFault::None);
    assert(unsigned_result.old_value == 0xFFFFFFFFu);
    assert(ram.read_word(0x100) == 5u);

    std::cout << "Signed/unsigned AMO comparison test passed!\n";
}
// Test virtual LR.W and SC.W in bare mode.
{
    Config cfg;
    cfg.harts = 1;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    // satp = 0 means bare mode (no address translation).
    VirtualMemorySeam memory(
        machine.ram(),
        0,
        coordinator
    );

    Hart& hart = machine.hart(0);

    machine.ram().write_word(0x100, 42);

    // LR.W reads memory and creates a reservation.
    LoadReservedResult lr = memory.load_reserved(hart, 0x100);

    assert(lr.fault == MemoryFault::None);
    assert(lr.value == 42);
    assert(hart.reservation_valid);
    assert(hart.reservation_address == 0x100);

    // SC.W writes a new value using the reservation.
    StoreConditionalResult sc =
        memory.store_conditional(hart, 0x100, 99);

    assert(sc.fault == MemoryFault::None);
    assert(sc.success);
    assert(machine.ram().read_word(0x100) == 99);
    assert(!hart.reservation_valid);

    std::cout << "Virtual LR.W / SC.W bare-mode test passed!\n";
}
// Test reservation invalidation after a virtual-memory store.
{
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    VirtualMemorySeam memory(
        machine.ram(),
        0,
        coordinator
    );

    Hart& hart0 = machine.hart(0);

    machine.ram().write_word(0x100, 10);

    // HART 0 reserves address 0x100.
    LoadReservedResult lr = memory.load_reserved(
        hart0,
        0x100
    );

    assert(lr.fault == MemoryFault::None);
    assert(lr.value == 10);
    assert(hart0.reservation_valid);

    // Simulate another HART writing to the same address.
    MemoryFault fault = memory.write_data(
        0x100,
        4,
        25
    );

    assert(fault == MemoryFault::None);

    // The write should invalidate HART 0's reservation.
    assert(!hart0.reservation_valid);

    // HART 0 attempts SC.W using the old reservation.
    StoreConditionalResult sc = memory.store_conditional(
        hart0,
        0x100,
        99
    );

    assert(sc.fault == MemoryFault::None);
    assert(!sc.success);

    // Failed SC.W must not overwrite the other write.
    assert(machine.ram().read_word(0x100) == 25);

    std::cout
        << "Virtual reservation invalidation test passed!\n";
}
// Test reservation invalidation after a virtual AMO.
{
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    VirtualMemorySeam memory(
        machine.ram(),
        0,
        coordinator
    );

    Hart& hart0 = machine.hart(0);

    machine.ram().write_word(0x100, 10);

    // HART 0 reserves address 0x100.
    LoadReservedResult lr = memory.load_reserved(
        hart0,
        0x100
    );

    assert(lr.fault == MemoryFault::None);
    assert(lr.value == 10);
    assert(hart0.reservation_valid);

    // Simulate another HART performing AMOADD.W.
    AtomicResult amo = memory.atomic_word(
        0x100,
        AtomicOp::Add,
        5
    );

    assert(amo.fault == MemoryFault::None);
    assert(amo.old_value == 10);

    // Memory should now contain 10 + 5.
    assert(machine.ram().read_word(0x100) == 15);

    // AMOADD.W should invalidate the reservation.
    assert(!hart0.reservation_valid);

    // SC.W should fail because the reservation is invalid.
    StoreConditionalResult sc = memory.store_conditional(
        hart0,
        0x100,
        99
    );

    assert(sc.fault == MemoryFault::None);
    assert(!sc.success);

    // Failed SC.W must leave memory unchanged.
    assert(machine.ram().read_word(0x100) == 15);

    std::cout
        << "Virtual AMO reservation invalidation test passed!\n";
}
// Test LR.W and SC.W with Sv32 address translation.
{
    Config cfg;
    cfg.harts = 1;
    cfg.mem_bytes = 16384;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    // Root page table at physical address 0x1000.
    machine.ram().write_word(
        0x1000,
        (2u << 10) | 0x1u
    );

    // Map virtual address 0x4000 to physical address 0x3000.
    // Flags: V=1, R=1, W=1, A=1, D=1.
    machine.ram().write_word(
        0x2000 + 4 * 4,
        (3u << 10) | 0xC7u
    );

    // Initial value at the physical address.
    machine.ram().write_word(0x3000, 42);

    uint32_t sv32_satp = 0x80000001u;

    VirtualMemorySeam memory(
        machine.ram(),
        sv32_satp,
        coordinator
    );

    Hart& hart = machine.hart(0);

    // LR.W uses the virtual address.
    LoadReservedResult lr = memory.load_reserved(
        hart,
        0x4000
    );

    assert(lr.fault == MemoryFault::None);
    assert(lr.value == 42);

    // Reservation must track the physical address.
    assert(hart.reservation_valid);
    assert(hart.reservation_address == 0x3000);

    // SC.W uses the same virtual address.
    StoreConditionalResult sc = memory.store_conditional(
        hart,
        0x4000,
        99
    );

    assert(sc.fault == MemoryFault::None);
    assert(sc.success);

    // Physical RAM should contain the new value.
    assert(machine.ram().read_word(0x3000) == 99);

    // Reservation should be cleared.
    assert(!hart.reservation_valid);

    std::cout
        << "Sv32 LR.W / SC.W translation test passed!\n";
}
// Test Sv32 aliasing and reservation invalidation.
{
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 16384;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    // Root page table at 0x1000.
    machine.ram().write_word(
        0x1000,
        (2u << 10) | 0x1u
    );

    // Map virtual 0x4000 to physical 0x3000.
    machine.ram().write_word(
        0x2000 + 4 * 4,
        (3u << 10) | 0xC7u
    );

    // Map virtual 0x5000 to the SAME physical address.
    machine.ram().write_word(
        0x2000 + 4 * 5,
        (3u << 10) | 0xC7u
    );

    machine.ram().write_word(0x3000, 10);

    VirtualMemorySeam memory(
        machine.ram(),
        0x80000001u,
        coordinator
    );

    Hart& hart0 = machine.hart(0);

    // Reserve using the first virtual address.
    LoadReservedResult lr =
        memory.load_reserved(hart0, 0x4000);

    assert(lr.fault == MemoryFault::None);
    assert(lr.value == 10);
    assert(hart0.reservation_valid);
    assert(hart0.reservation_address == 0x3000);

    // Simulate another HART storing through the alias.
    MemoryFault fault = memory.write_data(
        0x5000,
        4,
        25
    );

    assert(fault == MemoryFault::None);
    assert(machine.ram().read_word(0x3000) == 25);

    // The physical reservation must be invalidated.
    assert(!hart0.reservation_valid);

    // SC.W through the original virtual address must fail.
    StoreConditionalResult sc =
        memory.store_conditional(hart0, 0x4000, 99);

    assert(sc.fault == MemoryFault::None);
    assert(!sc.success);

    // Failed SC.W must not overwrite memory.
    assert(machine.ram().read_word(0x3000) == 25);

    std::cout
        << "Sv32 alias reservation invalidation test passed!\n";
}
// Test concurrent atomic increments from two HARTs.
{
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    PhysicalMemorySeam memory(
        machine.ram(),
        coordinator
    );

    constexpr uint32_t address = 0x100;
    constexpr int increments_per_hart = 1000;

    machine.ram().write_word(address, 0);

    auto increment = [&]() {
        for (int i = 0; i < increments_per_hart; ++i) {
            AtomicResult result = memory.atomic_word(
                address,
                AtomicOp::Add,
                1
            );

            assert(result.fault == MemoryFault::None);
        }
    };

    std::thread hart0(increment);
    std::thread hart1(increment);

    hart0.join();
    hart1.join();

    // Each HART increments the shared value 1000 times.
    assert(machine.ram().read_word(address) == 2000);

    std::cout
        << "Concurrent multi-HART AMOADD.W test passed!\n";
}
// Test HART-specific atomic operations with write-back caching.
for (uint32_t level = 1; level <= 3; ++level) {
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 16384;
    cfg.cache_levels = level;

    cfg.l1.type = CacheType::DirectMapped;
    cfg.l1.size_bytes = 1024;
    cfg.l1.block_size_exponent = 4;
    cfg.l1.write_policy = WritePolicy::WriteBack;
    // Configure L2.
cfg.l2.type = CacheType::SetAssociative;
cfg.l2.size_bytes = 2048;
cfg.l2.block_size_exponent = 5;
cfg.l2.ways_exponent = 2;
cfg.l2.write_policy = WritePolicy::WriteBack;

// Configure L3.
cfg.l3.type = CacheType::FullyAssociative;
cfg.l3.size_bytes = 4096;
cfg.l3.block_size_exponent = 6;
cfg.l3.write_policy = WritePolicy::WriteBack;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    constexpr uint32_t address = 0x100;

    machine.ram().write_word(address, 42);

    CacheHierarchy cache(cfg, machine.ram());

    PhysicalMemorySeam memory(
        machine.ram(),
        coordinator
    );

    memory.set_cache_hierarchy(cache);

    // HART 0 performs an atomic increment.
    AtomicResult first = memory.atomic_word_for_hart(
        0, address, AtomicOp::Add, 10
    );

    assert(first.fault == MemoryFault::None);
    assert(first.old_value == 42);
    assert(cache.is_hart_l1_hit(0, address));

    // HART 1 performs another atomic increment.
    AtomicResult second = memory.atomic_word_for_hart(
        1, address, AtomicOp::Add, 20
    );

    assert(second.fault == MemoryFault::None);
    assert(second.old_value == 52);

    // Verify cache ownership before another read.
    assert(cache.is_hart_l1_hit(1, address));
    assert(!cache.is_hart_l1_hit(0, address));

    // HART 1 should observe the final value.
    DataReadResult hart1_read =
        memory.read_data_for_hart(1, address, 4);

    assert(hart1_read.fault == MemoryFault::None);
    assert(hart1_read.value == 72);

    // HART 0 must observe the same updated value.
    DataReadResult hart0_read =
        memory.read_data_for_hart(0, address, 4);

    assert(hart0_read.fault == MemoryFault::None);
    assert(hart0_read.value == 72);

     std::cout
        << "Physical HART-specific AMO test passed! Cache level: "
        << level << "\n";
}

// Test concurrent LR.W / SC.W reservation invalidation.
{
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    PhysicalMemorySeam memory(
        machine.ram(),
        coordinator
    );

    constexpr uint32_t address = 0x100;

    machine.ram().write_word(address, 10);

    std::atomic<bool> reservation_ready{false};
    std::atomic<bool> write_complete{false};

    bool sc_success = true;

    // HART 0 reserves memory, then attempts SC.W.
    std::thread hart0([&]() {
        Hart& hart = machine.hart(0);

        LoadReservedResult lr =
            memory.load_reserved(hart, address);

        assert(lr.fault == MemoryFault::None);
        assert(lr.value == 10);

        reservation_ready.store(true);

        // Wait until the other thread completes its write.
        while (!write_complete.load()) {
            std::this_thread::yield();
        }

        StoreConditionalResult sc =
            memory.store_conditional(hart, address, 99);

        assert(sc.fault == MemoryFault::None);
        sc_success = sc.success;
    });

    // HART 1 writes to the reserved address.
    std::thread hart1([&]() {
        while (!reservation_ready.load()) {
            std::this_thread::yield();
        }

        MemoryFault fault =
            memory.write_data(address, 4, 25);

        assert(fault == MemoryFault::None);

        write_complete.store(true);
    });

    hart0.join();
    hart1.join();

    // HART 1's write must invalidate HART 0's reservation.
    assert(!sc_success);

    // Failed SC.W must not overwrite the value.
    assert(machine.ram().read_word(address) == 25);

    std::cout
        << "Concurrent LR.W / SC.W invalidation test passed!\n";
}
// Test concurrent LR.W / SC.W retry loops.
{
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    PhysicalMemorySeam memory(
        machine.ram(),
        coordinator
    );

    constexpr uint32_t address = 0x100;
    constexpr int increments_per_hart = 1000;

    machine.ram().write_word(address, 0);

    std::atomic<int> failed_attempts{0};

    auto increment = [&](Hart& hart) {
        for (int i = 0; i < increments_per_hart; ++i) {
            bool success = false;

            while (!success) {
                LoadReservedResult lr =
                    memory.load_reserved(hart, address);

                assert(lr.fault == MemoryFault::None);

                StoreConditionalResult sc =
                    memory.store_conditional(
                        hart,
                        address,
                        lr.value + 1
                    );

                assert(sc.fault == MemoryFault::None);

                success = sc.success;

                if (!success) {
                    failed_attempts.fetch_add(1);
                    std::this_thread::yield();
                }
            }
        }
    };

    std::thread hart0([&]() {
        increment(machine.hart(0));
    });

    std::thread hart1([&]() {
        increment(machine.hart(1));
    });

    hart0.join();
    hart1.join();

    assert(machine.ram().read_word(address) == 2000);

    std::cout
        << "Concurrent LR.W / SC.W retry test passed!\n";

    std::cout
        << "Failed SC.W attempts: "
        << failed_attempts.load() << '\n';
}
// Test forced LR.W / SC.W contention and retry.
{
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 1024;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    PhysicalMemorySeam memory(
        machine.ram(),
        coordinator
    );

    constexpr uint32_t address = 0x100;

    machine.ram().write_word(address, 0);

    std::atomic<int> reservations_ready{0};
    std::atomic<int> failed_attempts{0};

    auto increment = [&](Hart& hart) {
        // Both HARTs first reserve the same address.
        LoadReservedResult lr =
            memory.load_reserved(hart, address);

        assert(lr.fault == MemoryFault::None);
        assert(lr.value == 0);

        reservations_ready.fetch_add(1);

        // Wait until both reservations exist.
        while (reservations_ready.load() < 2) {
            std::this_thread::yield();
        }

        StoreConditionalResult sc =
            memory.store_conditional(
                hart,
                address,
                lr.value + 1
            );

        assert(sc.fault == MemoryFault::None);

        // Retry if the first SC.W failed.
        while (!sc.success) {
            failed_attempts.fetch_add(1);

            lr = memory.load_reserved(hart, address);

            assert(lr.fault == MemoryFault::None);

            sc = memory.store_conditional(
                hart,
                address,
                lr.value + 1
            );

            assert(sc.fault == MemoryFault::None);
        }
    };

    std::thread hart0([&]() {
        increment(machine.hart(0));
    });

    std::thread hart1([&]() {
        increment(machine.hart(1));
    });

    hart0.join();
    hart1.join();

    assert(machine.ram().read_word(address) == 2);
    assert(failed_attempts.load() >= 1);

    std::cout
        << "Forced LR.W / SC.W contention test passed!\n";

    std::cout
        << "Failed SC.W attempts: "
        << failed_attempts.load() << '\n';
}
// Test HART-aware virtual memory LOAD/STORE coherence.
{
    Config cfg;
cfg.harts = 2;
cfg.mem_bytes = 1024;
cfg.cache_levels = 1;

// Configure L1 cache.
cfg.l1.type = CacheType::DirectMapped;
cfg.l1.size_bytes = 1024;
cfg.l1.block_size_exponent = 4;
cfg.l1.write_policy = WritePolicy::WriteBack;

// Configure L2 cache.
cfg.l2.type = CacheType::SetAssociative;
cfg.l2.size_bytes = 2048;
cfg.l2.block_size_exponent = 5;
cfg.l2.ways_exponent = 2;
cfg.l2.write_policy = WritePolicy::WriteBack;

// Configure L3 cache.
cfg.l3.type = CacheType::FullyAssociative;
cfg.l3.size_bytes = 4096;
cfg.l3.block_size_exponent = 6;
cfg.l3.write_policy = WritePolicy::WriteBack;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    CacheHierarchy cache(cfg, machine.ram());

    VirtualMemorySeam memory(
        machine.ram(),
        0,
        coordinator
    );

    memory.set_cache_hierarchy(cache);

    constexpr uint32_t address = 0x100;

    machine.ram().write_word(address, 42);

    // HART 0 reads the original value.
    DataReadResult first =
        memory.read_data_for_hart(0, address, 4);

    assert(first.fault == MemoryFault::None);
    assert(first.value == 42);

    // HART 1 reads the same address.
    DataReadResult second =
        memory.read_data_for_hart(1, address, 4);

    assert(second.fault == MemoryFault::None);
    assert(second.value == 42);

    // HART 0 writes a new value.
    MemoryFault fault =
        memory.write_data_for_hart(0, address, 4, 99);

    assert(fault == MemoryFault::None);

    // HART 1 must observe the updated value.
    DataReadResult updated =
        memory.read_data_for_hart(1, address, 4);

    assert(updated.fault == MemoryFault::None);
    assert(updated.value == 99);

    std::cout
        << "Multi-HART virtual memory coherence test passed!\n";
}
// Test multi-HART cache coherence with Sv32 paging enabled.
{
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 16384;
    cfg.cache_levels = 1;

    // Configure L1.
    cfg.l1.type = CacheType::DirectMapped;
    cfg.l1.size_bytes = 1024;
    cfg.l1.block_size_exponent = 4;
    cfg.l1.write_policy = WritePolicy::WriteBack;

    // Configure L2.
    cfg.l2.type = CacheType::SetAssociative;
    cfg.l2.size_bytes = 2048;
    cfg.l2.block_size_exponent = 5;
    cfg.l2.ways_exponent = 2;
    cfg.l2.write_policy = WritePolicy::WriteBack;

    // Configure L3.
    cfg.l3.type = CacheType::FullyAssociative;
    cfg.l3.size_bytes = 4096;
    cfg.l3.block_size_exponent = 6;
    cfg.l3.write_policy = WritePolicy::WriteBack;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    // Root page table at physical address 0x1000.
    machine.ram().write_word(
        0x1000,
        (2u << 10) | 0x1u
    );

    // Map virtual 0x4000 to physical 0x3000.
    machine.ram().write_word(
        0x2000 + 4 * 4,
        (3u << 10) | 0xC7u
    );

    machine.ram().write_word(0x3000, 42);

    CacheHierarchy cache(cfg, machine.ram());

    VirtualMemorySeam memory(
        machine.ram(),
        0x80000001u,
        coordinator
    );

    memory.set_cache_hierarchy(cache);

    // Both HARTs read the same virtual address.
    DataReadResult first =
        memory.read_data_for_hart(0, 0x4000, 4);

    DataReadResult second =
        memory.read_data_for_hart(1, 0x4000, 4);

    assert(first.fault == MemoryFault::None);
    assert(first.value == 42);

    assert(second.fault == MemoryFault::None);
    assert(second.value == 42);

    // HART 0 updates the translated physical memory.
    MemoryFault fault =
        memory.write_data_for_hart(0, 0x4000, 4, 99);

    assert(fault == MemoryFault::None);

    // HART 1 must observe the updated value.
    DataReadResult updated =
        memory.read_data_for_hart(1, 0x4000, 4);

    assert(updated.fault == MemoryFault::None);
    assert(updated.value == 99);

    std::cout
        << "Multi-HART Sv32 coherence test passed!\n";
}
// Test HART-specific AMO operations with Sv32 paging.
for (uint32_t level = 1; level <= 3; ++level) {
    Config cfg;
    cfg.harts = 2;
    cfg.mem_bytes = 16384;
    cfg.cache_levels = level;

    // Configure L1.
    cfg.l1.type = CacheType::DirectMapped;
    cfg.l1.size_bytes = 1024;
    cfg.l1.block_size_exponent = 4;
    cfg.l1.write_policy = WritePolicy::WriteBack;

    // Configure L2.
    cfg.l2.type = CacheType::SetAssociative;
    cfg.l2.size_bytes = 2048;
    cfg.l2.block_size_exponent = 5;
    cfg.l2.ways_exponent = 2;
    cfg.l2.write_policy = WritePolicy::WriteBack;

    // Configure L3.
    cfg.l3.type = CacheType::FullyAssociative;
    cfg.l3.size_bytes = 4096;
    cfg.l3.block_size_exponent = 6;
    cfg.l3.write_policy = WritePolicy::WriteBack;

    Machine machine(cfg);
    AtomicMemory coordinator(machine);

    constexpr uint32_t virtual_address = 0x4000;
    constexpr uint32_t physical_address = 0x3000;

    // Initialize the root page table.
    machine.ram().write_word(
        0x1000,
        (2u << 10) | 0x1u
    );

    // Map virtual 0x4000 to physical 0x3000.
    machine.ram().write_word(
        0x2000 + 4 * 4,
        (3u << 10) | 0xC7u
    );

    // Initialize the shared physical value.
    machine.ram().write_word(physical_address, 42);

    CacheHierarchy cache(cfg, machine.ram());

    VirtualMemorySeam memory(
        machine.ram(),
        0x80000001u,
        coordinator
    );

    memory.set_cache_hierarchy(cache);

    // HART 0 performs an atomic increment.
    AtomicResult first = memory.atomic_word_for_hart(
        0, virtual_address, AtomicOp::Add, 10
    );

    assert(first.fault == MemoryFault::None);
    assert(first.old_value == 42);
    assert(cache.is_hart_l1_hit(0, physical_address));

    // HART 1 performs another atomic increment.
    AtomicResult second = memory.atomic_word_for_hart(
        1, virtual_address, AtomicOp::Add, 20
    );

    assert(second.fault == MemoryFault::None);
    assert(second.old_value == 52);

    // Verify private cache ownership.
    assert(cache.is_hart_l1_hit(1, physical_address));
    assert(!cache.is_hart_l1_hit(0, physical_address));

    // HART 1 reads the updated virtual address.
    DataReadResult hart1_read =
        memory.read_data_for_hart(
            1, virtual_address, 4
        );

    assert(hart1_read.fault == MemoryFault::None);
    assert(hart1_read.value == 72);

    // HART 0 must observe the same updated value.
    DataReadResult hart0_read =
        memory.read_data_for_hart(
            0, virtual_address, 4
        );

    assert(hart0_read.fault == MemoryFault::None);
    assert(hart0_read.value == 72);

        std::cout
        << "Virtual HART-specific Sv32 AMO test passed! Cache level: "
        << level << "\n";

}
// Test Modified ownership transfer between HARTs.
{
    Config config;
    config.cache_levels = 1;
    config.coherency = CoherencyProtocol::Dir;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2 = config.l1;
    config.l3 = config.l1;

    Ram ram(256);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);

    uint8_t value = 0;

    // HART 0 loads and modifies the block.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(cache.write_byte_for_hart(0, 0, 99));

    // Write-back keeps RAM unchanged initially.
    assert(ram.read_byte(0) == 42);

    // HART 1 writes to the same block.
    assert(cache.write_byte_for_hart(1, 0, 77));

    // HART 0's old copy must be invalidated.
    CacheLine* hart0_line =
        cache.get_hart_l1(0).find_line(0);

    assert(hart0_line == nullptr);

    // HART 1 must own the Modified block.
    CacheLine* hart1_line =
        cache.get_hart_l1(1).find_line(0);

    assert(hart1_line != nullptr);
    assert(hart1_line->mesi == MesiState::Modified);

    // HART 0 must receive HART 1's latest value.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 77);

    std::cout << "-cC dir Modified ownership transfer test passed!\n";
}
// Test Modified ownership transfer between HARTs.
{
    Config config;
    config.cache_levels = 1;
    config.coherency = CoherencyProtocol::Dir;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2 = config.l1;
    config.l3 = config.l1;

    Ram ram(256);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);

    uint8_t value = 0;

    // HART 0 reads and modifies the block.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(cache.write_byte_for_hart(0, 0, 99));

    // Write-back keeps RAM unchanged initially.
    assert(ram.read_byte(0) == 42);

    // HART 1 writes to the same block.
    assert(cache.write_byte_for_hart(1, 0, 77));

    // HART 0's old copy must be invalidated.
    CacheLine* hart0_line =
        cache.get_hart_l1(0).find_line(0);

    assert(hart0_line == nullptr);

    // HART 1 must own the Modified block.
    CacheLine* hart1_line =
        cache.get_hart_l1(1).find_line(0);

    assert(hart1_line != nullptr);
    assert(hart1_line->mesi == MesiState::Modified);

    // HART 0 must receive HART 1's latest value.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 77);

    std::cout << "-cC dir Modified ownership transfer test passed!\n";
}
// Test Modified ownership transfer between HARTs.
{
    Config config;
    config.cache_levels = 1;
    config.coherency = CoherencyProtocol::Dir;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;
    config.l2 = config.l1;
    config.l3 = config.l1;

    Ram ram(256);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);
    uint8_t value = 0;

    // HART 0 modifies the block.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(cache.write_byte_for_hart(0, 0, 99));
    assert(ram.read_byte(0) == 42);

    // HART 1 takes ownership and writes a new value.
    assert(cache.write_byte_for_hart(1, 0, 77));

    // HART 0's previous copy must be invalidated.
    assert(cache.get_hart_l1(0).find_line(0) == nullptr);

    // HART 1 must own the Modified block.
    CacheLine* hart1_line = cache.get_hart_l1(1).find_line(0);
    assert(hart1_line != nullptr);
    assert(hart1_line->mesi == MesiState::Modified);

    // HART 0 must receive the latest value.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 77);

    std::cout << "-cC dir Modified ownership transfer test passed!\n";
}
// Test structural stall behavior on an L1 cache miss.
// Test structural stall behavior on an L1 cache miss.
{
    Config cfg;
    cfg.harts = 1;
    cfg.mem_bytes = 8192;
    cfg.cache_levels = 1;

    // L1 cache configuration
    cfg.l1.type = CacheType::DirectMapped;
    cfg.l1.size_bytes = 1024;
    cfg.l1.block_size_exponent = 4;
    cfg.l1.write_policy = WritePolicy::WriteBack;

    // L2 cache configuration
    cfg.l2.type = CacheType::SetAssociative;
    cfg.l2.size_bytes = 2048;
    cfg.l2.block_size_exponent = 5;
    cfg.l2.ways_exponent = 2;
    cfg.l2.write_policy = WritePolicy::WriteBack;

    // L3 cache configuration
    cfg.l3.type = CacheType::FullyAssociative;
    cfg.l3.size_bytes = 4096;
    cfg.l3.block_size_exponent = 6;
    cfg.l3.write_policy = WritePolicy::WriteBack;

    Machine machine(cfg);
    CacheHierarchy cache(cfg, machine.ram());

    PhysicalMemorySeam memory(machine.ram());
    memory.set_cache_hierarchy(cache);
        Hart& hart = machine.hart(0);

    // Initialize memory.
    machine.ram().write_word(0x100, 100);

    // First access should miss in L1.
    uint32_t delay =
        memory.memory_access_delay(0, 0x100, 4, false);

    assert(delay == 2);

    // Prepare a load instruction.
    Instruction load;
    load.valid = true;
    load.inst = 0x0000A103u; // LW x2, 0(x1)
    load.rd = 2;
    load.writes_rd = true;
    load.result = 0x100;

    hart.execute_memory.current = load;

    // Begin the structural stall.
    hart.memory_stall = true;
    hart.memory_stall_cycles = delay;

    hart.memory_writeback.insert_bubble();
    hart.commit_pipeline();

    // The load must remain in the Memory stage.
    assert(hart.execute_memory.current.valid);
    assert(hart.execute_memory.current.inst == load.inst);
    assert(!hart.memory_writeback.current.valid);

    // Simulate the memory delay.
    while (hart.memory_stall_cycles > 0) {
        --hart.memory_stall_cycles;
    }

    // Resume the pipeline.
    hart.memory_stall = false;

    MemoryStage memory_stage;
    memory_stage.process(hart, memory);

    // Verify the correct value was loaded.
    assert(hart.memory_writeback.next.valid);
    assert(hart.memory_writeback.next.result == 100);

    hart.commit_pipeline();

    assert(hart.memory_writeback.current.valid);
    assert(hart.memory_writeback.current.result == 100);

    // The second access should hit in L1.
    assert(
        memory.memory_access_delay(0, 0x100, 4, false) == 0
    );

    std::cout << "Structural memory stall test passed!\n";
}
// Category H: Verify level-dependent memory latency.
{
    Config cfg;
    cfg.harts = 1;
    cfg.mem_bytes = 8192;
    cfg.cache_levels = 3;

    cfg.l1.type = CacheType::DirectMapped;
    cfg.l1.size_bytes = 1024;
    cfg.l1.block_size_exponent = 4;

    cfg.l2.type = CacheType::SetAssociative;
    cfg.l2.size_bytes = 2048;
    cfg.l2.block_size_exponent = 5;
    cfg.l2.ways_exponent = 2;

    cfg.l3.type = CacheType::FullyAssociative;
    cfg.l3.size_bytes = 4096;
    cfg.l3.block_size_exponent = 6;

    Machine machine(cfg);
    CacheHierarchy cache(cfg, machine.ram());

    PhysicalMemorySeam memory(machine.ram());
    memory.set_cache_hierarchy(cache);

    machine.ram().write_word(0x100, 100);

    // All cache levels miss: 6 additional cycles.
    assert(memory.memory_access_delay(
        0, 0x100, 4, false) == 6);

    std::cout << "RAM latency: 6 cycles passed!\n";

    // Populate L3 only.
    assert(cache.load_block_from_ram(3, 0x100));

    assert(memory.memory_access_delay(
        0, 0x100, 4, false) == 4);

    std::cout << "L3 latency: 4 cycles passed!\n";

    // Populate HART 0's private L2.
CacheLevel& private_l2 = cache.get_hart_l2(0);

std::vector<uint8_t> l2_block(
    private_l2.block_size()
);

const uint64_t l2_block_start =
    (0x100 / private_l2.block_size()) *
    private_l2.block_size();

for (uint64_t i = 0;
     i < private_l2.block_size();
     ++i) {

    l2_block[i] = machine.ram().read_byte(
        l2_block_start + i
    );
}

assert(private_l2.insert_block(
    l2_block_start, l2_block
));

    assert(memory.memory_access_delay(
        0, 0x100, 4, false) == 2);

    std::cout << "L2 latency: 2 cycles passed!\n";
    // Another HART must not receive a private L2 hit.
assert(cache.hart_access_delay(1, 0x100) == 4);

std::cout
    << "Private L2 latency isolation test passed!\n";

    // Populate the requesting HART's L1.
    DataReadResult result =
        memory.read_data_for_hart(0, 0x100, 4);

    assert(result.fault == MemoryFault::None);
    assert(result.value == 100);

    assert(memory.memory_access_delay(
        0, 0x100, 4, false) == 0);

    std::cout << "L1 latency: 0 cycles passed!\n";

    std::cout << "Category H multi-level latency test passed!\n";
}
// Category H: Verify latency for all cache configurations.
{
    for (int levels = 0; levels <= 3; ++levels) {
        Config cfg;
        cfg.harts = 1;
        cfg.mem_bytes = 8192;
        cfg.cache_levels = levels;

        cfg.l1.type = CacheType::DirectMapped;
        cfg.l1.size_bytes = 1024;
        cfg.l1.block_size_exponent = 4;

        cfg.l2.type = CacheType::SetAssociative;
        cfg.l2.size_bytes = 2048;
        cfg.l2.block_size_exponent = 5;
        cfg.l2.ways_exponent = 2;

        cfg.l3.type = CacheType::FullyAssociative;
        cfg.l3.size_bytes = 4096;
        cfg.l3.block_size_exponent = 6;

        Machine machine(cfg);
        CacheHierarchy cache(cfg, machine.ram());

        PhysicalMemorySeam memory(machine.ram());
        memory.set_cache_hierarchy(cache);

        machine.ram().write_word(0x100, 100);

        // Verify cold-access latency.
        uint32_t expected_delay =
            2u * static_cast<uint32_t>(levels);

        assert(memory.memory_access_delay(
            0, 0x100, 4, false) == expected_delay);

        // Verify correct data is returned.
        DataReadResult result =
            memory.read_data_for_hart(0, 0x100, 4);

        assert(result.fault == MemoryFault::None);
        assert(result.value == 100);

        // Verify no additional delay after reading.
        assert(memory.memory_access_delay(
            0, 0x100, 4, false) == 0);

        std::cout << "-cL " << levels
                  << " latency configuration test passed!\n";
    }

    std::cout << "All cache latency configurations passed!\n";
}
// Category B: Test sub-word loads and stores.
{
    Hart hart(0);
    Ram ram(1024);
    PhysicalMemorySeam memory(ram);
    MemoryStage stage;

    // Bytes at 0x100: 80 FF 34 12
    ram.write_word(0x100, 0x1234FF80u);

    auto test_load = [&](uint32_t funct3, uint32_t expected) {
        Instruction inst;
        inst.valid = true;
        inst.inst = (funct3 << 12) | 0x03u;
        inst.rd = 5;
        inst.writes_rd = true;
        inst.result = 0x100;

        hart.execute_memory.current = inst;
        stage.process(hart, memory);

        assert(hart.memory_writeback.next.valid);
        assert(hart.memory_writeback.next.result == expected);
    };

    // Signed byte: 0x80 becomes 0xFFFFFF80.
    test_load(0x0u, 0xFFFFFF80u); // LB

    // Unsigned byte: 0x80 remains 0x00000080.
    test_load(0x4u, 0x00000080u); // LBU

    // Signed halfword: 0xFF80 becomes 0xFFFFFF80.
    test_load(0x1u, 0xFFFFFF80u); // LH

    // Unsigned halfword: 0xFF80 remains 0x0000FF80.
    test_load(0x5u, 0x0000FF80u); // LHU

    // Test SB: only the lowest byte should change.
    Instruction sb;
    sb.valid = true;
    sb.inst = 0x23u; // STORE opcode, funct3 = 0
    sb.result = 0x100;
    sb.strval = 0xABu;

    hart.execute_memory.current = sb;
    stage.process(hart, memory);

    assert(ram.read_word(0x100) == 0x1234FFABu);

    // Test SH: only the lowest two bytes should change.
    Instruction sh;
    sh.valid = true;
    sh.inst = (0x1u << 12) | 0x23u;
    sh.result = 0x100;
    sh.strval = 0x5678u;

    hart.execute_memory.current = sh;
    stage.process(hart, memory);

    assert(ram.read_word(0x100) == 0x12345678u);

    std::cout << "Category B sub-word load/store tests passed!\n";
}

return 0;
}