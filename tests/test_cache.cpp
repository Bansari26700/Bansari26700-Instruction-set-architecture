
#include "cache.hpp"
#include "cache_hierarchy.hpp"

#include <cassert>
#include <iostream>

int main() {
    // Test dirty L1 cache eviction.
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 64;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteBack;
        
        config.l2.type = CacheType::SetAssociative;
        config.l2.size_bytes = 2048;
        config.l2.block_size_exponent = 5;
        config.l2.ways_exponent = 3;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        ram.write_byte(0x100, 10);
        ram.write_byte(0x140, 20);
        
        // Load the original block into L1.
        assert(hierarchy.load_block_from_ram(1, 0x100));
        
        // Modify it using write-back caching.
        assert(hierarchy.write_byte(0x100, 99));
        
        // RAM should still contain the original value.
        assert(ram.read_byte(0x100) == 10);
        
        // These addresses map to the same direct-mapped set.
        assert(hierarchy.load_block_from_ram(1, 0x140));
        
        // Eviction must save the modified value to RAM.
        assert(ram.read_byte(0x100) == 99);
        
        uint8_t value = 0;
        assert(hierarchy.read_byte(0x140, value));
        assert(value == 20);
        
        std::cout << "Dirty L1 eviction test passed!\n";
    }
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 1024;
        config.l1.block_size_exponent = 4;
        
        config.l2.type = CacheType::DirectMapped;
        config.l2.size_bytes = 64;
        config.l2.block_size_exponent = 5;
        config.l2.write_policy = WritePolicy::WriteBack;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        ram.write_byte(0x100, 10);
        ram.write_byte(0x140, 20);
        
        // Load both blocks into L2, one at a time.
        assert(hierarchy.load_block_from_ram(2, 0x100));
        
        // Modify the cached block.
        assert(hierarchy.write_byte(0x100, 99));
        
        // Verify that RAM has not changed yet.
        assert(ram.read_byte(0x100) == 10);
        
        // Force eviction from the same L2 set.
        assert(hierarchy.load_block_from_ram(2, 0x140));
        
        // Dirty L2 data should now be written back to RAM.
        assert(ram.read_byte(0x100) == 99);
        
        std::cout << "Dirty L2 eviction test passed!\n";
    }
    // Test dirty L3 cache eviction.
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 1024;
        config.l1.block_size_exponent = 4;
        
        config.l2.type = CacheType::SetAssociative;
        config.l2.size_bytes = 2048;
        config.l2.block_size_exponent = 5;
        config.l2.ways_exponent = 3;
        
        config.l3.type = CacheType::DirectMapped;
        config.l3.size_bytes = 128;
        config.l3.block_size_exponent = 6;
        config.l3.write_policy = WritePolicy::WriteBack;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        ram.write_byte(0x100, 10);
        ram.write_byte(0x180, 20);
        
        // Load the original block into L3.
        assert(hierarchy.load_block_from_ram(3, 0x100));
        
        // Modify the L3 cached value.
        assert(hierarchy.write_byte(0x100, 99));
        
        // Write-back should delay the RAM update.
        assert(ram.read_byte(0x100) == 10);
        
        // Both addresses map to the same L3 set.
        assert(hierarchy.load_block_from_ram(3, 0x180));
        
        // Eviction should write the modified data to RAM.
        assert(ram.read_byte(0x100) == 99);
        
        uint8_t value = 0;
        assert(hierarchy.read_byte(0x180, value));
        assert(value == 20);
        
        std::cout << "Dirty L3 eviction test passed!\n";
    }
    // Test L1 dirty eviction into an L2 write-back cache.
    {
        Config config;
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 64;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteBack;
        
        config.l2.type = CacheType::DirectMapped;
        config.l2.size_bytes = 256;
        config.l2.block_size_exponent = 5;
        config.l2.write_policy = WritePolicy::WriteBack;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        ram.write_byte(0x100, 10);
        ram.write_byte(0x140, 20);
        
        // Load the original block into L1.
        assert(hierarchy.load_block_from_ram(1, 0x100));
        
        // Modify the L1 block.
        assert(hierarchy.write_byte(0x100, 99));
        
        // RAM must retain the original value.
        assert(ram.read_byte(0x100) == 10);
        
        // Evict the modified block from L1.
        assert(hierarchy.load_block_from_ram(1, 0x140));
        
        // L2 write-back should retain the modified value.
        // RAM should not be updated yet.
        assert(ram.read_byte(0x100) == 10);
        
        uint8_t value = 0;
        assert(hierarchy.read_byte(0x100, value));
        assert(value == 99);
        
        std::cout << "L1-to-L2 write-back propagation test passed!\n";
    }
    // Test L2 dirty eviction into an L3 write-back cache.
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 1024;
        config.l1.block_size_exponent = 4;
        
        config.l2.type = CacheType::DirectMapped;
        config.l2.size_bytes = 64;
        config.l2.block_size_exponent = 5;
        config.l2.write_policy = WritePolicy::WriteBack;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        config.l3.write_policy = WritePolicy::WriteBack;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        ram.write_byte(0x100, 10);
        ram.write_byte(0x140, 20);
        
        
        // Load the original block into L2.
        assert(hierarchy.load_block_from_ram(2, 0x100));
        
        // Modify the L2 block.
        assert(hierarchy.write_byte(0x100, 99));
        
        // RAM should still contain the original value.
        assert(ram.read_byte(0x100) == 10);
        
        // Force eviction from the same L2 set.
        assert(hierarchy.load_block_from_ram(2, 0x140));
        
        // L3 write-back should retain the modified data.
        // RAM should not be updated yet.
        assert(ram.read_byte(0x100) == 10);
        
        uint8_t value = 0;
        
        // The modified value should be available from L3.
        assert(hierarchy.read_cached_byte(3, 0x100, value));
        assert(value == 99);
        
        std::cout << "L2-to-L3 write-back propagation test passed!\n";
    }
    // Test end-to-end write-back through L1, L2, L3, and RAM.
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 64;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteBack;
        
        config.l2.type = CacheType::DirectMapped;
        config.l2.size_bytes = 64;
        config.l2.block_size_exponent = 5;
        config.l2.write_policy = WritePolicy::WriteBack;
        
        config.l3.type = CacheType::DirectMapped;
        config.l3.size_bytes = 128;
        config.l3.block_size_exponent = 6;
        config.l3.write_policy = WritePolicy::WriteBack;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        ram.write_byte(0x100, 10);
        
        // Load and modify the original L1 block.
        assert(hierarchy.load_block_from_ram(1, 0x100));
        assert(hierarchy.write_byte(0x100, 99));
        
        // Force L1 eviction.
        assert(hierarchy.load_block_from_ram(1, 0x140));
        
        // The modified data should now be retained in L2.
        assert(ram.read_byte(0x100) == 10);
        
        // Force L2 eviction.
        assert(hierarchy.load_block_from_ram(2, 0x180));
        
        // The modified data should now be retained in L3.
        assert(ram.read_byte(0x100) == 10);
        
        // Force L3 eviction.
        assert(hierarchy.load_block_from_ram(3, 0x200));
        
        // The modified data should finally reach RAM.
        assert(ram.read_byte(0x100) == 99);
        
        std::cout << "End-to-end write-back test passed!\n";
    }
    // Test mixed write policies across cache levels.
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 64;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteBack;
        
        config.l2.type = CacheType::DirectMapped;
        config.l2.size_bytes = 256;
        config.l2.block_size_exponent = 5;
        config.l2.write_policy = WritePolicy::WriteThrough;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        config.l3.write_policy = WritePolicy::WriteBack;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        ram.write_byte(0x100, 10);
        ram.write_byte(0x140, 20);
        
        // Load the original block into L1.
        assert(hierarchy.load_block_from_ram(1, 0x100));
        
        // Modify the L1 block.
        assert(hierarchy.write_byte(0x100, 99));
        
        // RAM should remain unchanged while L1 is dirty.
        assert(ram.read_byte(0x100) == 10);
        
        // Force the dirty L1 block into L2.
        assert(hierarchy.load_block_from_ram(1, 0x140));
        
        // L2 write-through should forward the data into L3.
        uint8_t value = 0;
        assert(hierarchy.read_cached_byte(3, 0x100, value));
        assert(value == 99);
        
        // L3 write-back should delay the RAM update.
        assert(ram.read_byte(0x100) == 10);
        
        std::cout << "Mixed write-policy test passed!\n";
    }
    // Test reloading data after L3 dirty eviction.
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 64;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteBack;
        
        config.l2.type = CacheType::DirectMapped;
        config.l2.size_bytes = 64;
        config.l2.block_size_exponent = 5;
        config.l2.write_policy = WritePolicy::WriteBack;
        
        config.l3.type = CacheType::DirectMapped;
        config.l3.size_bytes = 128;
        config.l3.block_size_exponent = 6;
        config.l3.write_policy = WritePolicy::WriteBack;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        ram.write_byte(0x100, 10);
        
        // Modify the original block in L1.
        assert(hierarchy.load_block_from_ram(1, 0x100));
        assert(hierarchy.write_byte(0x100, 99));
        
        // Evict L1 into L2.
        assert(hierarchy.load_block_from_ram(1, 0x140));
        
        // Evict L2 into L3.
        assert(hierarchy.load_block_from_ram(2, 0x180));
        
        // Evict L3 into RAM.
        assert(hierarchy.load_block_from_ram(3, 0x200));
        
        assert(ram.read_byte(0x100) == 99);
        
        // Reload the original address and verify its value.
        uint8_t value = 0;
        assert(hierarchy.read_byte(0x100, value));
        assert(value == 99);
        
        std::cout << "Cache reload after dirty eviction test passed!\n";
    }
    // Test consistency when multiple cache levels hold the same address.
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 1024;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteBack;
        
        config.l2.type = CacheType::SetAssociative;
        config.l2.size_bytes = 2048;
        config.l2.block_size_exponent = 5;
        config.l2.ways_exponent = 3;
        config.l2.write_policy = WritePolicy::WriteBack;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        config.l3.write_policy = WritePolicy::WriteBack;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        ram.write_byte(0x100, 10);
        
        // Load the same address into all three cache levels.
        assert(hierarchy.load_block_from_ram(1, 0x100));
        assert(hierarchy.load_block_from_ram(2, 0x100));
        assert(hierarchy.load_block_from_ram(3, 0x100));
        
        // Modify the cached value.
        assert(hierarchy.write_byte(0x100, 99));
        
        // Verify that all cached copies contain the updated value.
        uint8_t value = 0;
        
        assert(hierarchy.read_cached_byte(1, 0x100, value));
        assert(value == 99);
        
        assert(hierarchy.read_cached_byte(2, 0x100, value));
        assert(value == 99);
        
        assert(hierarchy.read_cached_byte(3, 0x100, value));
        assert(value == 99);
        
        // RAM should remain unchanged until write-back.
        assert(ram.read_byte(0x100) == 10);
        
        std::cout << "Multi-level cache consistency test passed!\n";
    }
    // Test that L1 write-back preserves other bytes in an L2 block.
    
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 64;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteBack;
        
        config.l2.type = CacheType::DirectMapped;
        config.l2.size_bytes = 256;
        config.l2.block_size_exponent = 5;
        config.l2.write_policy = WritePolicy::WriteBack;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        config.l3.write_policy = WritePolicy::WriteBack;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        // Both addresses belong to the same 32-byte L2 block.
        ram.write_byte(0x100, 10);
        ram.write_byte(0x110, 20);
        
        // Load the complete block into L2.
        assert(hierarchy.load_block_from_ram(2, 0x100));
        
        // Load the first 16-byte block into L1.
        assert(hierarchy.load_block_from_ram(1, 0x100));
        
        // Modify the first L1 block.
        assert(hierarchy.write_byte(0x100, 99));
        
        // Force eviction from L1.
        assert(hierarchy.load_block_from_ram(1, 0x140));
        
        uint8_t value = 0;
        
        // The modified byte must reach L2.
        assert(hierarchy.read_cached_byte(2, 0x100, value));
        assert(value == 99);
        
        // The other half of the L2 block must remain unchanged.
        assert(hierarchy.read_cached_byte(2, 0x110, value));
        assert(value == 20);
        
        // RAM must remain unchanged while L2 is dirty.
        assert(ram.read_byte(0x100) == 10);
        
        std::cout << "L1-to-L2 block preservation test passed!\n";
    }
    // Test that L2 write-back preserves unrelated bytes in L3.
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 64;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteBack;
        
        config.l2.type = CacheType::DirectMapped;
        config.l2.size_bytes = 64;
        config.l2.block_size_exponent = 5;
        config.l2.write_policy = WritePolicy::WriteBack;
        
        config.l3.type = CacheType::DirectMapped;
        config.l3.size_bytes = 128;
        config.l3.block_size_exponent = 6;
        config.l3.write_policy = WritePolicy::WriteBack;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        // Both addresses belong to the same 64-byte L3 block.
        ram.write_byte(0x100, 10);
        ram.write_byte(0x120, 20);
        
        // Load the complete L3 block.
        assert(hierarchy.load_block_from_ram(3, 0x100));
        
        // Load the first 32-byte block into L2.
        assert(hierarchy.load_block_from_ram(2, 0x100));
        
        // Modify the first L2 block.
        assert(hierarchy.write_byte(0x100, 99));
        
        // Force L2 eviction and propagation into L3.
        assert(hierarchy.load_block_from_ram(2, 0x140));
        
        uint8_t value = 0;
        
        // Modified byte should reach L3.
        assert(hierarchy.read_cached_byte(3, 0x100, value));
        assert(value == 99);
        
        // The other half of the L3 block must remain unchanged.
        assert(hierarchy.read_cached_byte(3, 0x120, value));
        assert(value == 20);
        
        // RAM should remain unchanged while L3 is dirty.
        assert(ram.read_byte(0x100) == 10);
        
        std::cout << "L2-to-L3 block preservation test passed!\n";
    }
    // Test that L1 does not return stale data after an L2 update.
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 1024;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteThrough;
        
        config.l2.type = CacheType::DirectMapped;
        config.l2.size_bytes = 256;
        config.l2.block_size_exponent = 5;
        config.l2.write_policy = WritePolicy::WriteBack;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        ram.write_byte(0x100, 10);
        
        // Load the same address into L1 and L2.
        assert(hierarchy.load_block_from_ram(1, 0x100));
        assert(hierarchy.load_block_from_ram(2, 0x100));
        
        // Modify the address while both levels contain it.
        assert(hierarchy.write_byte(0x100, 99));
        
        uint8_t value = 0;
        
        // Both cached copies should contain the latest value.
        assert(hierarchy.read_cached_byte(1, 0x100, value));
        assert(value == 99);
        
        assert(hierarchy.read_cached_byte(2, 0x100, value));
        assert(value == 99);
        
        // RAM should remain unchanged while L2 uses write-back.
        assert(ram.read_byte(0x100) == 10);
        
        std::cout << "Stale-cache prevention test passed!\n";
    }
    // Test write-through updates to RAM and cached copies.
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 1024;
        config.l1.block_size_exponent = 4;
        
        config.l2.type = CacheType::SetAssociative;
        config.l2.size_bytes = 2048;
        config.l2.block_size_exponent = 5;
        config.l2.ways_exponent = 3;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        // Initialize RAM.
        ram.write_byte(0x500, 42);
        
        // Load the same address into all three cache levels.
        assert(hierarchy.load_block_from_ram(1, 0x500));
        assert(hierarchy.load_block_from_ram(2, 0x500));
        assert(hierarchy.load_block_from_ram(3, 0x500));
        
        // Write a new value through the hierarchy.
        assert(hierarchy.write_byte(0x500, 99));
        
        // Verify RAM received the new value.
        assert(ram.read_byte(0x500) == 99);
        
        // Verify every cached copy received the new value.
        uint8_t value = 0;
        
        for (int level = 1; level <= 3; ++level) {
            assert(hierarchy.read_cached_byte(level, 0x500, value));
            assert(value == 99);
        }
        std::cout << "Cache write-through test passed!\n";
    }
    // Test cache hierarchy initialization.
    Config hierarchy_config;
    hierarchy_config.l1.type = CacheType::DirectMapped;
    hierarchy_config.l1.size_bytes = 1024;
    hierarchy_config.l1.block_size_exponent = 4;
    
    hierarchy_config.l2.type = CacheType::SetAssociative;
    hierarchy_config.l2.size_bytes = 2048;
    hierarchy_config.l2.block_size_exponent = 5;
    hierarchy_config.l2.ways_exponent = 3;
    
    hierarchy_config.l3.type = CacheType::FullyAssociative;
    hierarchy_config.l3.size_bytes = 4096;
    hierarchy_config.l3.block_size_exponent = 6;
    Ram hierarchy_ram(4096);

    CacheHierarchy hierarchy(hierarchy_config, hierarchy_ram);
    // Test automatic cache reading from RAM.
    hierarchy_ram.write_byte(0x700, 123);
    
    uint8_t automatic_value = 0;
    
    // Initially, the address is not cached.
    assert(hierarchy.find_cached_level(0x700) == 0);
    
    // Automatically read the byte through the hierarchy.
    assert(hierarchy.read_byte(0x700, automatic_value));
    
    // Verify the correct value was returned.
    assert(automatic_value == 123);
    
    // The block should now be cached in L1.
    assert(hierarchy.find_cached_level(0x700) == 1);
    
    // Read again to verify the L1 cache hit.
    automatic_value = 0;
    assert(hierarchy.read_byte(0x700, automatic_value));
    assert(automatic_value == 123);
    
    std::cout << "Automatic cache reading test passed!"
    << std::endl;
    // Test automatic reading from L2.
    std::vector<uint8_t> automatic_l2_block(32, 77);
    
    // Insert a block directly into L2.
    assert(hierarchy.insert_into_level(
        2, 0x800, automatic_l2_block
    ));
    
    // Verify the address is in L2, not L1.
    assert(hierarchy.find_cached_level(0x800) == 2);
    
    // Read automatically through the cache hierarchy.
    uint8_t l2_read_value = 0;
    
    assert(hierarchy.read_byte(0x800, l2_read_value));
    assert(l2_read_value == 77);
    
    // Reading from L2 should promote the block into L1.
    assert(hierarchy.find_cached_level(0x800) == 1);
    
    // Verify the promoted byte is correct.
    uint8_t promoted_value = 0;
    
    assert(hierarchy.read_cached_byte(
        1,
        0x800,
        promoted_value
    ));
    
    assert(promoted_value == 77);
    
    std::cout << "L2-to-L1 cache promotion test passed!"
    << std::endl;
    
    std::cout << "Automatic L2 cache reading test passed!"
    << std::endl;
    // Test loading a cache block from RAM into L1.
    // Initialize 16 bytes in RAM with known values.
    for (uint64_t i = 0; i < 16; ++i) {
        hierarchy_ram.write_byte(0x400 + i, static_cast<uint8_t>(i + 10));
    }
    
    // The address should initially be absent from all caches.
    assert(hierarchy.find_cached_level(0x400) == 0);
    
    // Load the block containing 0x400 from RAM into L1.
    assert(hierarchy.load_block_from_ram(1, 0x400));
    
    // Verify that L1 now contains the block.
    assert(hierarchy.find_cached_level(0x400) == 1);
    assert(hierarchy.find_cached_level(0x40F) == 1);
    // Verify that L1 preserved the original cached bytes.
    
    uint8_t cached_value = 0;
    
    for (uint64_t i = 0; i < 16; ++i) {
        assert(hierarchy.read_cached_byte(
            1,
            0x400 + i,
            cached_value
        ));
        
        assert(cached_value == static_cast<uint8_t>(i + 10));
    }
    
    std::cout << "Cached byte preservation test passed!"
    << std::endl;
    // Test loading a 32-byte RAM block into L2.
    for (uint64_t i = 0; i < 32; ++i) {
        hierarchy_ram.write_byte(
            0x500 + i,
            static_cast<uint8_t>(i + 20)
        );
    }
    
    // Address should initially be absent from all caches.
    assert(hierarchy.find_cached_level(0x500) == 0);
    
    // Load the block from RAM into L2.
    assert(hierarchy.load_block_from_ram(2, 0x500));
    
    // Verify the address is now cached in L2.
    assert(hierarchy.find_cached_level(0x500) == 2);
    
    // Verify every byte matches RAM.
    uint8_t l2_value = 0;
    
    for (uint64_t i = 0; i < 32; ++i) {
        assert(hierarchy.read_cached_byte(
            2,
            0x500 + i,
            l2_value
        ));
        assert(l2_value == static_cast<uint8_t>(i + 20));
    }
    std::cout << "RAM-to-L2 cache loading test passed!"
    << std::endl;
    // Test loading a 64-byte RAM block into L3.
    for (uint64_t i = 0; i < 64; ++i) {
        hierarchy_ram.write_byte(
            0x600 + i,
            static_cast<uint8_t>(i + 30)
        );
    }
    
    // Initially, the address should not be cached.
    assert(hierarchy.find_cached_level(0x600) == 0);
    
    // Load the block from RAM into L3.
    assert(hierarchy.load_block_from_ram(3, 0x600));
    
    // Verify the block is now in L3.
    assert(hierarchy.find_cached_level(0x600) == 3);
    
    // Verify all 64 bytes.
    uint8_t l3_value = 0;
    
    for (uint64_t i = 0; i < 64; ++i) {
        assert(hierarchy.read_cached_byte(
            3,
            0x600 + i,
            l3_value
        ));
        
        assert(l3_value == static_cast<uint8_t>(i + 30));
    }
    
    std::cout << "RAM-to-L3 cache loading test passed!"
    << std::endl;

    // Change RAM after loading the block into L1.
    // This should not change the already cached data.
    for (uint64_t i = 0; i < 16; ++i) {
        hierarchy_ram.write_byte(0x400 + i, 99);
    }
    
    // Loading the same block again should not overwrite
    // the existing cached copy.
    assert(hierarchy.load_block_from_ram(1, 0x400));
    
    // The address should still be present in L1.
    assert(hierarchy.find_cached_level(0x400) == 1);
    
    std::cout << "RAM-to-L1 repeated loading test passed!"
    << std::endl;
    
    std::cout << "RAM-to-L1 cache loading test passed!"
    << std::endl;
    // All cache levels should initially be empty.
    assert(hierarchy.find_cached_level(0x100) == 0);
    // Create a 16-byte block for L1.
    std::vector<uint8_t> l1_block(16, 42);
    
    // Insert the block at address 0x100.
    assert(hierarchy.insert_into_level(1, 0x100, l1_block));
    
    // The address should now be found in L1.
    assert(hierarchy.find_cached_level(0x100) == 1);
    
    // Another address in the same block should also hit.
    assert(hierarchy.find_cached_level(0x108) == 1);
    // Test an L2 cache hit.
    // L2 uses 32-byte blocks.
    std::vector<uint8_t> l2_block(32, 55);
    
    assert(hierarchy.insert_into_level(2, 0x200, l2_block));
    assert(hierarchy.find_cached_level(0x200) == 2);
    assert(hierarchy.find_cached_level(0x210) == 2);
    
    std::cout << "L2 cache hierarchy hit test passed!"
    << std::endl;
    
    // Test an L3 cache hit.
    // L3 uses 64-byte blocks.
    std::vector<uint8_t> l3_block(64, 77);
    
    assert(hierarchy.insert_into_level(3, 0x300, l3_block));
    assert(hierarchy.find_cached_level(0x300) == 3);
    assert(hierarchy.find_cached_level(0x320) == 3);
    
    std::cout << "L3 cache hierarchy hit test passed!"
    << std::endl;
    
    std::cout << "L1 cache hierarchy hit test passed!"
    << std::endl;
    
    std::cout << "Cache hierarchy miss test passed!"
    << std::endl;

    std::cout << "Cache hierarchy initialization test passed!"
              << std::endl;
    CacheConfig config;

    config.type = CacheType::DirectMapped;
    config.size_bytes = 1024;
    config.block_size_exponent = 4;

    CacheLevel cache(config);

    // 1024 bytes / 16 bytes per block = 64 sets.
    assert(cache.block_size() == 16);
    assert(cache.set_count() == 64);
    assert(cache.ways() == 1);

    // Initially, the cache should be empty.
    assert(cache.find_line(0x100) == nullptr);

    // Locate the set for address 0x100.
    CacheSet& set = cache.set_for(0x100);

    // Block number = 0x100 / 16 = 16.
    // Tag = 16 / 64 = 0.
    set.lines[0].valid = true;
    set.lines[0].mesi = MesiState::Exclusive;
    set.lines[0].tag = 0;

    // Address 0x100 should now hit.
    assert(cache.find_line(0x100) != nullptr);

    // Address 0x108 is in the same cache block.
    assert(cache.find_line(0x108) != nullptr);

    // Address 0x500 maps to the same set,
    // but has a different tag.
    assert(cache.find_line(0x500) == nullptr);

    // Test 8-way set-associative cache.
    CacheConfig sa_config;
    sa_config.type = CacheType::SetAssociative;
    sa_config.size_bytes = 2048;
    sa_config.block_size_exponent = 5;
    sa_config.ways_exponent = 3;

    CacheLevel sa_cache(sa_config);

    assert(sa_cache.block_size() == 32);
    assert(sa_cache.ways() == 8);
    assert(sa_cache.set_count() == 8);

    // Initially, all cache lines should be invalid.
    assert(sa_cache.find_line(0x100) == nullptr);

    // Insert a valid line into way 3.
    CacheSet& sa_set = sa_cache.set_for(0x100);

    sa_set.lines[3].valid = true;
    sa_set.lines[3].mesi = MesiState::Exclusive;
    sa_set.lines[3].tag = 1;

    assert(sa_cache.find_line(0x100) != nullptr);
    assert(sa_cache.find_line(0x110) != nullptr);

    std::cout << "Set-associative cache test passed!\n";

    // Test fully-associative cache.
    CacheConfig fa_config;
    fa_config.type = CacheType::FullyAssociative;
    fa_config.size_bytes = 4096;
    fa_config.block_size_exponent = 6;

    CacheLevel fa_cache(fa_config);

    assert(fa_cache.block_size() == 64);
    assert(fa_cache.set_count() == 1);
    assert(fa_cache.ways() == 64);

    CacheSet& fa_set = fa_cache.set_for(0x200);

    fa_set.lines[5].valid = true;
    fa_set.lines[5].mesi = MesiState::Exclusive;
    fa_set.lines[5].tag = 8;

    assert(fa_cache.find_line(0x200) != nullptr);
    assert(fa_cache.find_line(0x220) != nullptr);

    std::cout << "Fully-associative cache test passed!\n";

    // Test FIFO, LRU, and LFU replacement policies.
    for (EvictionPolicy policy : {
             EvictionPolicy::FIFO,
             EvictionPolicy::LRU,
             EvictionPolicy::LFU
         }) {

        CacheConfig replacement_config;
        replacement_config.type = CacheType::SetAssociative;
        replacement_config.size_bytes = 64;
        replacement_config.block_size_exponent = 4;
        replacement_config.ways_exponent = 2;
        replacement_config.eviction_policy = policy;

        CacheLevel replacement_cache(replacement_config);

        // Two ways, one set.
        assert(replacement_cache.ways() == 4);
        assert(replacement_cache.set_count() == 1);

        CacheSet& replacement_set =
            replacement_cache.set_for(0x100);

        // Fill all four ways.
        for (int i = 0; i < 4; ++i) {
            CacheLine& line = replacement_set.lines[i];

            line.valid = true;
            line.mesi = MesiState::Exclusive;
            line.tag = static_cast<uint64_t>(i);

            replacement_cache.record_insertion(line);
        }

        // Way 0 was inserted first.
        // Access way 0 to make it recently used and more frequent.
        replacement_cache.record_access(
            replacement_set.lines[0]
        );

        CacheLine* victim =
            replacement_cache.select_victim(0x100);

        if (policy == EvictionPolicy::FIFO) {
            // FIFO ignores later accesses.
            assert(victim == &replacement_set.lines[0]);
            std::cout << "FIFO eviction test passed!\n";
        }
        else if (policy == EvictionPolicy::LRU) {
            // Way 1 is now least recently used.
            assert(victim == &replacement_set.lines[1]);
            std::cout << "LRU eviction test passed!\n";
        }
        else {
            // Way 0 has frequency 2.
            // Ways 1-3 have frequency 1.
            // The oldest among them is way 1.
            assert(victim == &replacement_set.lines[1]);
            std::cout << "LFU eviction test passed!\n";
        }
    }
    
    // Test cache-block insertion and replacement.
    CacheConfig insert_config;
    insert_config.type = CacheType::DirectMapped;
    insert_config.size_bytes = 64;
    insert_config.block_size_exponent = 4;

    CacheLevel insert_cache(insert_config);

    // Each cache block contains 16 bytes.
    std::vector<uint8_t> first_block(16, 42);
    std::vector<uint8_t> second_block(16, 99);

    // Insert the first block at address 0x100.
    assert(insert_cache.insert_block(0x100, first_block));

    CacheLine* first_line = insert_cache.find_line(0x100);

    assert(first_line != nullptr);
    assert(first_line->data[0] == 42);
    assert(first_line->data[15] == 42);

    std::cout << "Cache insertion test passed!\n";

    // Address 0x140 maps to the same set as 0x100
    // but has a different tag.
    assert(insert_cache.insert_block(0x140, second_block));

    // The original line should have been replaced.
    assert(insert_cache.find_line(0x100) == nullptr);

    CacheLine* second_line = insert_cache.find_line(0x140);

    assert(second_line != nullptr);
    assert(second_line->data[0] == 99);

    std::cout << "Cache replacement test passed!\n";

    // Dirty lines must not be silently discarded.
    second_line->dirty = true;

    std::vector<uint8_t> third_block(16, 77);

    assert(!insert_cache.insert_block(0x180, third_block));

    // The dirty line must remain intact.
    assert(insert_cache.find_line(0x140) != nullptr);
    assert(insert_cache.find_line(0x180) == nullptr);

    std::cout << "Dirty-line protection test passed!\n";

    std::cout << "Cache lookup test passed!\n";
    // Test automatic promotion from L3 to L2 to L1.
    {
        Config config;
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 1024;
        config.l1.block_size_exponent = 4;
        
        config.l2.type = CacheType::SetAssociative;
        config.l2.size_bytes = 2048;
        config.l2.block_size_exponent = 5;
        config.l2.ways_exponent = 3;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        // Initialize RAM with known values.
        for (uint64_t i = 0; i < 64; ++i) {
            ram.write_byte(0x600 + i, static_cast<uint8_t>(i + 10));
        }
        
        // Initially, no cache contains this address.
        assert(hierarchy.find_cached_level(0x600) == 0);
        
        // Load the block into L3 only.
        assert(hierarchy.load_block_from_ram(3, 0x600));
        assert(hierarchy.find_cached_level(0x600) == 3);
        
        // Read the byte through the automatic cache hierarchy.
        uint8_t value = 0;
        assert(hierarchy.read_byte_for_hart(0, 0x605, value));
        // Verify the correct value was returned.
        
        assert(value == 15);
        
       
       // Verify the block was promoted into HART 0's L1.
       assert(hierarchy.is_hart_l1_hit(0, 0x605));
        
        // Verify the block exists in HART 0's private L2.
CacheLevel& hart_l2 = hierarchy.get_hart_l2(0);

CacheLine* l2_line = hart_l2.find_line(0x605);

assert(l2_line != nullptr);
assert(l2_line->valid);
assert(l2_line->mesi != MesiState::Invalid);

assert(l2_line->data[
    0x605 % hart_l2.block_size()
] == 15);
        // Access a conflicting block to evict the original L1 block.
uint8_t eviction_value = 0;
assert(hierarchy.read_byte_for_hart(0, 0xA05, eviction_value));

// Verify the original block was evicted from HART 0's L1.
assert(!hierarchy.is_hart_l1_hit(0, 0x605));
// Verify the original block remains in HART 0's private L2.
l2_line = hart_l2.find_line(0x605);

assert(l2_line != nullptr);
assert(l2_line->valid);
assert(l2_line->mesi != MesiState::Invalid);

assert(l2_line->data[
    0x605 % hart_l2.block_size()
] == 15);

// Read the original block again.
assert(hierarchy.read_byte_for_hart(0, 0x605, value));
assert(value == 15);

// Verify the block was promoted back into L1.
assert(hierarchy.is_hart_l1_hit(0, 0x605));

std::cout << "Per-HART L2 promotion after L1 eviction test passed!\n";
// Verify regular cache hierarchy promotion independently.
for (uint64_t i = 0; i < 64; ++i) {
    ram.write_byte(
        0x700 + i,
        static_cast<uint8_t>(i + 10)
    );
}

// Verify the new address is not cached.
assert(hierarchy.find_cached_level(0x705) == 0);

// Populate L3 only.
assert(hierarchy.load_block_from_ram(3, 0x700));
assert(hierarchy.find_cached_level(0x705) == 3);

// Read through the regular cache hierarchy.
uint8_t regular_value = 0;
assert(hierarchy.read_byte(0x705, regular_value));
assert(regular_value == 15);

// Verify promotion into regular L1.
assert(hierarchy.find_cached_level(0x705) == 1);

// Verify promotion into L2.
uint8_t regular_l2_value = 0;
assert(hierarchy.read_cached_byte(
    2, 0x705, regular_l2_value
));
assert(regular_l2_value == 15);

std::cout << "Regular L3-to-L2-to-L1 promotion test passed!\n";
        
        std::cout << "L3-to-L2-to-L1 promotion test passed!\n";
    }
    // Test configuration for L1 write-back caching.
    
    {
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 1024;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteBack;
        
        config.l2.type = CacheType::SetAssociative;
        config.l2.size_bytes = 2048;
        config.l2.block_size_exponent = 5;
        config.l2.ways_exponent = 3;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        
        Ram ram(8192);
        CacheHierarchy hierarchy(config, ram);
        
        // Initialize RAM and load the block into L1.
        ram.write_byte(0x600, 42);
        
        assert(hierarchy.load_block_from_ram(1, 0x600));
        assert(hierarchy.find_cached_level(0x600) == 1);
        
        std::cout << "Write-back cache configuration test passed!\n";
        
    }
    // Test that write-back delays updates to RAM.
    
    {
        
        Config config;
        
        config.l1.type = CacheType::DirectMapped;
        config.l1.size_bytes = 1024;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteBack;
        
        config.l2.type = CacheType::SetAssociative;
        config.l2.size_bytes = 2048;
        config.l2.block_size_exponent = 5;
        config.l2.ways_exponent = 3;
        
        config.l3.type = CacheType::FullyAssociative;
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        
        Ram ram(8192);
        ram.write_byte(0x600, 42);
        
        CacheHierarchy hierarchy(config, ram);
        
        // Load the block into L1 before writing.
        assert(hierarchy.load_block_from_ram(1, 0x600));
        
        // Write the new value through the cache.
        assert(hierarchy.write_byte(0x600, 99));
        
        // Write-back should leave RAM unchanged for now.
        assert(ram.read_byte(0x600) == 42);
        
        // The cached value should be updated.
        uint8_t value = 0;
        assert(hierarchy.read_cached_byte(1, 0x600, value));
        assert(value == 99);
        std::cout << "Write-back delayed RAM update test passed!\n";
    }
    // Test -cL 0: bypass all caches.
    {
        Config config;
        config.cache_levels = 0;
        
        // Provide valid cache geometry for construction,
        // even though all caches are disabled.
        config.l1.size_bytes = 64;
        config.l1.block_size_exponent = 4;
        
        config.l2.size_bytes = 256;
        config.l2.block_size_exponent = 5;
        
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        
        Ram ram(4096);
        CacheHierarchy cache(config, ram);
        
        const uint64_t address = 128;
        const uint8_t expected = 77;
        
        // Write directly to RAM.
        assert(cache.write_byte(address, expected));
        
        // Verify RAM contains the written value.
        assert(ram.read_byte(address) == expected);
        
        // Read through the hierarchy (RAM-only mode).
        uint8_t actual = 0;
        assert(cache.read_byte(address, actual));
        assert(actual == expected);
        
        // No cache level should report a hit.
        assert(cache.find_cached_level(address) == 0);
        
        std::cout << "-cL 0 RAM-only test passed!\n";
    }
    // Test -cL 1: dirty L1 eviction writes directly to RAM.
    {
        Config config;
        config.cache_levels = 1;
        
        config.l1.size_bytes = 16;
        config.l1.block_size_exponent = 4;
        
        config.l2.size_bytes = 256;
        config.l2.block_size_exponent = 5;
        
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        
        config.l1.write_policy = WritePolicy::WriteBack;
        
        Ram ram(4096);
        CacheHierarchy cache(config, ram);
        
        uint8_t value = 0;
        
        // Load the first block into L1.
        assert(cache.read_byte(0, value));
        
        // Modify it using write-back.
        assert(cache.write_byte(0, 99));
        
        // RAM should still contain the original value
        assert(ram.read_byte(0) == 0);
        
        // Access a different block to evict the dirty L1 line.
        assert(cache.read_byte(32, value));
        
        // The evicted value must now be in RAM.
        assert(ram.read_byte(0) == 99);
        
        std::cout << "-cL 1 dirty eviction test passed!\n";
    }
    // Test -cL 2: dirty L2 eviction writes to RAM.
    {
        Config config;
        config.cache_levels = 2;
        
        config.l1.size_bytes = 16;
        config.l1.block_size_exponent = 4;
        config.l1.write_policy = WritePolicy::WriteBack;
        
        config.l2.size_bytes = 32;
        config.l2.block_size_exponent = 5;
        config.l2.write_policy = WritePolicy::WriteBack;
        
        config.l3.size_bytes = 4096;
        config.l3.block_size_exponent = 6;
        
        Ram ram(4096);
        CacheHierarchy cache(config, ram);
        
        uint8_t value = 0;
        
        // Load and modify the first block.
        assert(cache.read_byte(0, value));
        assert(cache.write_byte(0, 99));
        
        // RAM should not be updated immediately.
        assert(ram.read_byte(0) == 0);
        
        // Evict the dirty L1 line into L2.
        assert(cache.read_byte(64, value));
        
        // L2 should now contain the modified block.
        assert(cache.find_cached_level(0) == 2);
        
        // RAM should still contain the original value.
        assert(ram.read_byte(0) == 0);
        
        // Create another dirty block in L1.
        assert(cache.read_byte(64, value));
        assert(cache.write_byte(64, 55));
        
        assert(cache.read_byte(128, value));
        
        
        // Dirty data must eventually reach RAM.
        assert(ram.read_byte(0) == 99);
        
        std::cout << "-cL 2 dirty eviction test passed!\n";
    }
    // Test -cL 2: L1 write-back and L2 write-through.
{
    Config config;
    config.cache_levels = 2;

    config.l1.size_bytes = 16;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2.size_bytes = 32;
    config.l2.block_size_exponent = 5;
    config.l2.write_policy = WritePolicy::WriteThrough;

    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;

    Ram ram(4096);
    CacheHierarchy cache(config, ram);

    uint8_t value = 0;

    // Load address 0 into L1.
    assert(cache.read_byte(0, value));

    // Modify L1 without immediately updating RAM.
    assert(cache.write_byte(0, 77));
    assert(ram.read_byte(0) == 0);

    // Evict dirty L1 data into L2.
    assert(cache.read_byte(64, value));

    // Since L2 uses write-through, RAM must be updated.
    assert(ram.read_byte(0) == 77);

    // Verify the modified block is present in L2.
    assert(cache.find_cached_level(0) == 2);

    std::cout << "-cL 2 L2 write-through test passed!\n";
}
// Test -cL 3: all three cache levels enabled.
{
    Config config;
    config.cache_levels = 3;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;

    config.l2.size_bytes = 256;
    config.l2.block_size_exponent = 5;

    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;

    Ram ram(4096);
    CacheHierarchy cache(config, ram);

    uint8_t value = 0;

    // Load a block into L3.
    assert(cache.load_block_from_ram(3, 128));
    assert(cache.find_cached_level(128) == 3);

    // Read the block and promote it through L2 into L1.
    assert(cache.read_byte(128, value));

    // The block should now be available in L1.
    assert(cache.find_cached_level(128) == 1);

    std::cout << "-cL 3 full hierarchy test passed!\n";
}
// Test that each HART has an independent L1 cache.
{
    Config config;
    config.cache_levels = 3;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;

    config.l2.size_bytes = 256;
    config.l2.block_size_exponent = 5;

    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;

    Ram ram(4096);
    CacheHierarchy cache(config, ram);

    CacheLevel& hart0_l1 = cache.get_hart_l1(0);
    CacheLevel& hart1_l1 = cache.get_hart_l1(1);

    // Different HARTs must have different L1 caches.
    assert(&hart0_l1 != &hart1_l1);

    // Requesting the same HART returns its existing cache.
    assert(&hart0_l1 == &cache.get_hart_l1(0));

    // Insert a block only into HART 0's L1.
    std::vector<uint8_t> block(16, 42);
    assert(hart0_l1.insert_block(0, block));

    // HART 0 has the block; HART 1 does not.
    assert(hart0_l1.find_line(0) != nullptr);
    assert(hart1_l1.find_line(0) == nullptr);

    std::cout << "Per-HART L1 cache isolation test passed!\n";
}
// Test MESI state initialization for a new cache line.
{
    Config config;
    config.cache_levels = 3;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;

    config.l2.size_bytes = 256;
    config.l2.block_size_exponent = 5;

    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;

    Ram ram(4096);
    CacheHierarchy cache(config, ram);

    CacheLevel& hart0_l1 = cache.get_hart_l1(0);

    // Insert a block into HART 0's L1 cache.
    std::vector<uint8_t> block(16, 42);
    assert(hart0_l1.insert_block(0, block));

    CacheLine* line = hart0_l1.find_line(0);

    assert(line != nullptr);
    assert(line->valid);
    assert(!line->dirty);
    assert(line->mesi == MesiState::Exclusive);

    std::cout << "MESI Exclusive initialization test passed!\n";
}
// Test MESI Exclusive-to-Shared transition.
{
    Config config;
    config.cache_levels = 3;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;

    config.l2.size_bytes = 256;
    config.l2.block_size_exponent = 5;

    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;

    Ram ram(4096);
    CacheHierarchy cache(config, ram);

    CacheLevel& hart0_l1 = cache.get_hart_l1(0);

    // HART 0 initially owns the block exclusively.
    std::vector<uint8_t> block(16, 42);
    assert(hart0_l1.insert_block(0, block));

    CacheLine* line = hart0_l1.find_line(0);

    assert(line != nullptr);
    assert(line->mesi == MesiState::Exclusive);

    // Simulate HART 1 requesting the same block.
    cache.mark_other_harts_shared(1, 0);

    // HART 0 must downgrade from Exclusive to Shared.
    assert(line->mesi == MesiState::Shared);

    std::cout << "MESI Exclusive-to-Shared test passed!\n";
}
// Test private L2 MESI sharing between HARTs.
{
    Config config;
    config.cache_levels = 3;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;

    config.l2.size_bytes = 256;
    config.l2.block_size_exponent = 5;

    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;

    Ram ram(4096);
    CacheHierarchy cache(config, ram);

    CacheLevel& hart0_l2 = cache.get_hart_l2(0);
    CacheLevel& hart1_l2 = cache.get_hart_l2(1);

    // Insert a block only into HART 0's private L2.
    std::vector<uint8_t> block(32, 42);
    assert(hart0_l2.insert_block(0, block));

    CacheLine* line = hart0_l2.find_line(0);

    assert(line != nullptr);
    assert(line->valid);
    assert(!line->dirty);
    assert(line->mesi == MesiState::Exclusive);

    // Verify that the L2 caches are independent.
    assert(hart1_l2.find_line(0) == nullptr);

    // HART 1 detects HART 0's cached copy.
    assert(cache.other_hart_has_copy(1, 0));

    // HART 0 must not count its own cached copy.
    assert(!cache.other_hart_has_copy(0, 0));

    // An uncached address must not report a copy.
    assert(!cache.other_hart_has_copy(1, 128));

    // Simulate HART 1 requesting the same block.
    cache.mark_other_harts_shared(1, 0);

    assert(line->mesi == MesiState::Shared);
    assert(line->valid);
    assert(!line->dirty);
    assert(line->data[0] == 42);

    std::cout << "Private L2 MESI sharing test passed!\n";
}
// Test automatic MESI sharing between two HARTs.
{
    Config config;
    config.cache_levels = 3;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;

    config.l2.size_bytes = 256;
    config.l2.block_size_exponent = 5;

    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;

    Ram ram(4096);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);

    uint8_t value = 0;

    // HART 0 reads the block first.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 42);

    CacheLine* hart0_line =
        cache.get_hart_l1(0).find_line(0);

    assert(hart0_line != nullptr);
    assert(hart0_line->mesi == MesiState::Exclusive);

    // HART 1 reads the same block.
    assert(cache.read_byte_for_hart(1, 0, value));
    assert(value == 42);

    CacheLine* hart1_line =
        cache.get_hart_l1(1).find_line(0);

    assert(hart1_line != nullptr);

    // Both HARTs should now share the block.
    assert(hart0_line->mesi == MesiState::Shared);
    assert(hart1_line->mesi == MesiState::Shared);

    std::cout << "Automatic MESI sharing test passed!\n";
}
// Test MESI invalidation of another HART's shared cache line.
{
    Config config;
    config.cache_levels = 3;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;

    config.l2.size_bytes = 256;
    config.l2.block_size_exponent = 5;

    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;

    Ram ram(4096);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);

    uint8_t value = 0;

    // Both HARTs read the same block.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(cache.read_byte_for_hart(1, 0, value));

    CacheLine* hart0_line =
        cache.get_hart_l1(0).find_line(0);

    CacheLine* hart1_line =
        cache.get_hart_l1(1).find_line(0);

    assert(hart0_line != nullptr);
    assert(hart1_line != nullptr);

    assert(hart0_line->mesi == MesiState::Shared);
    assert(hart1_line->mesi == MesiState::Shared);

    // Simulate HART 0 requesting exclusive ownership.
    assert(cache.invalidate_other_harts(0, 0));

    // HART 1 must lose its copy.
    assert(hart1_line->mesi == MesiState::Invalid);
    assert(!hart1_line->valid);

    // HART 0's copy must remain valid.
    assert(hart0_line->valid);

    std::cout << "MESI shared-line invalidation test passed!\n";
}
// Test automatic invalidation when a HART writes.
{
    Config config;
    config.cache_levels = 3;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;

    config.l2.size_bytes = 256;
    config.l2.block_size_exponent = 5;

    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;

    Ram ram(4096);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);

    uint8_t value = 0;

    // Both HARTs read the same address.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(cache.read_byte_for_hart(1, 0, value));

    CacheLine* hart0_line =
        cache.get_hart_l1(0).find_line(0);

    CacheLine* hart1_line =
        cache.get_hart_l1(1).find_line(0);

    assert(hart0_line != nullptr);
    assert(hart1_line != nullptr);
    assert(hart0_line->mesi == MesiState::Shared);
    assert(hart1_line->mesi == MesiState::Shared);

    // HART 0 writes a new value.
    assert(cache.write_byte_for_hart(0, 0, 99));

    // HART 0 should own the modified block.
    assert(hart0_line->mesi == MesiState::Modified);

    // HART 1's old copy must be invalidated.
    assert(hart1_line->mesi == MesiState::Invalid);
    assert(!hart1_line->valid);

    // HART 0 must read its newly written value.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 99);
    // HART 1 reads again after its old copy was invalidated.
assert(cache.read_byte_for_hart(1, 0, value));

// HART 1 must receive the latest value written by HART 0.
assert(value == 99);

    std::cout << "Automatic MESI write invalidation test passed!\n";
}
// Test MESI Modified-to-Shared transition with write-back.
{
    Config config;
    config.cache_levels = 3;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2.size_bytes = 256;
    config.l2.block_size_exponent = 5;

    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;

    Ram ram(4096);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);

    uint8_t value = 0;

    // HART 0 reads and then modifies the block.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(cache.write_byte_for_hart(0, 0, 99));

    CacheLine* hart0_line =
        cache.get_hart_l1(0).find_line(0);

    assert(hart0_line != nullptr);
    assert(hart0_line->mesi == MesiState::Modified);
    assert(hart0_line->dirty);

    // Write-back should initially leave RAM unchanged.
    assert(ram.read_byte(0) == 42);

    // HART 1 reads the modified block.
    assert(cache.read_byte_for_hart(1, 0, value));
    assert(value == 99);

    CacheLine* hart1_line =
        cache.get_hart_l1(1).find_line(0);

    assert(hart1_line != nullptr);

    // Both copies should now be Shared and clean.
    assert(hart0_line->mesi == MesiState::Shared);
    assert(hart1_line->mesi == MesiState::Shared);
    assert(!hart0_line->dirty);

    // Snooping should have written the latest value to RAM.
    assert(ram.read_byte(0) == 99);

    std::cout << "MESI Modified-to-Shared write-back test passed!\n";
}
{
    Config config;
    config.cache_levels = 1;
    config.coherency = CoherencyProtocol::None;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;  // 2^4 = 16 bytes
    config.l1.type = CacheType::DirectMapped;
    config.l2 = config.l1;
    config.l3 = config.l1;

    Ram ram(1024);
    ram.write_byte(100, 42);

    CacheHierarchy hierarchy(config, ram);

    uint8_t value = 0;

    // Both HARTs initially cache the same value.
    assert(hierarchy.read_byte_for_hart(0, 100, value));
    assert(value == 42);

    assert(hierarchy.read_byte_for_hart(1, 100, value));
    assert(value == 42);

    // HART 0 writes a new value.
    assert(hierarchy.write_byte_for_hart(0, 100, 99));

    // With coherence disabled, HART 1 retains its stale copy.
    assert(hierarchy.read_byte_for_hart(1, 100, value));
    assert(value == 42);

    std::cout << "-cC none coherence-disabled test passed!\n";
}
// Test directory-based MESI coherence (-cC dir).
{
    Config config;
    config.cache_levels = 3;
    config.coherency = CoherencyProtocol::Dir;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2.size_bytes = 256;
    config.l2.block_size_exponent = 5;

    config.l3.size_bytes = 4096;
    config.l3.block_size_exponent = 6;

    Ram ram(4096);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);

    uint8_t value = 0;

    // HART 0 reads the original value.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 42);

    // HART 1 reads the same block.
    assert(cache.read_byte_for_hart(1, 0, value));
    assert(value == 42);

    CacheLine* hart0_line =
        cache.get_hart_l1(0).find_line(0);

    CacheLine* hart1_line =
        cache.get_hart_l1(1).find_line(0);

    assert(hart0_line != nullptr);
    assert(hart1_line != nullptr);

    // Both HARTs should share the block.
    assert(hart0_line->mesi == MesiState::Shared);
    assert(hart1_line->mesi == MesiState::Shared);

    // HART 0 modifies the block.
    assert(cache.write_byte_for_hart(0, 0, 99));

    assert(hart0_line->mesi == MesiState::Modified);
    assert(hart1_line->mesi == MesiState::Invalid);
    assert(!hart1_line->valid);

    // With write-back, RAM should still contain the old value.
    assert(ram.read_byte(0) == 42);

    // HART 1 reads again and must receive the updated value.
    assert(cache.read_byte_for_hart(1, 0, value));
    assert(value == 99);

    // The modified block has been written back and shared.
    assert(ram.read_byte(0) == 99);
    assert(hart0_line->mesi == MesiState::Shared);

    std::cout << "-cC dir coherence test passed!\n";
}
// Test dirty L1 eviction with directory coherence (-cC dir).
{
    Config config;
    config.cache_levels = 1;
    config.coherency = CoherencyProtocol::Dir;

    // One cache line forces eviction when another block is loaded.
    config.l1.size_bytes = 16;
    config.l1.block_size_exponent = 4;
    config.l1.type = CacheType::DirectMapped;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2 = config.l1;
    config.l3 = config.l1;

    Ram ram(256);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);
    ram.write_byte(16, 55);

    uint8_t value = 0;

    // HART 0 loads the first block.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 42);

    // HART 0 modifies the block.
    assert(cache.write_byte_for_hart(0, 0, 99));

    // Write-back delays the RAM update.
    assert(ram.read_byte(0) == 42);

    // Loading a conflicting block forces eviction.
    assert(cache.read_byte_for_hart(0, 16, value));
    assert(value == 55);

    // The dirty block must be written back before replacement.
    assert(ram.read_byte(0) == 99);

    // The original block should no longer be in HART 0's L1.
    assert(cache.get_hart_l1(0).find_line(0) == nullptr);

    // HART 1 must receive the updated value.
    assert(cache.read_byte_for_hart(1, 0, value));
    assert(value == 99);

    std::cout << "-cC dir dirty eviction test passed!\n";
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

{
    // Test per-HART dirty L1 eviction with L2 write-back.
    Config config;
    config.cache_levels = 2;
    config.coherency = CoherencyProtocol::Dir;

    config.l1.type = CacheType::DirectMapped;
    config.l1.size_bytes = 16;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2.type = CacheType::DirectMapped;
    config.l2.size_bytes = 64;
    config.l2.block_size_exponent = 5;
    config.l2.write_policy = WritePolicy::WriteBack;

    config.l3 = config.l2;

    Ram ram(256);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);
    ram.write_byte(16, 55);

    uint8_t value = 0;

    // HART 0 loads and modifies address 0.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(cache.write_byte_for_hart(0, 0, 99));

    // Write-back must delay the RAM update.
    assert(ram.read_byte(0) == 42);

    // Force eviction from HART 0's L1.
    assert(cache.read_byte_for_hart(0, 16, value));
    assert(value == 55);

    // The old line must no longer be in L1.
    assert(cache.get_hart_l1(0).find_line(0) == nullptr);

    // L2 should retain the modified data.
    // Verify dirty data was transferred to HART 0's private L2.
CacheLevel& private_l2 = cache.get_hart_l2(0);

CacheLine* private_l2_line = private_l2.find_line(0);

assert(private_l2_line != nullptr);
assert(private_l2_line->valid);
assert(private_l2_line->mesi != MesiState::Invalid);
assert(private_l2_line->dirty);
assert(private_l2_line->data[0] == 99);

    // L2 write-back must not update RAM yet.
    assert(ram.read_byte(0) == 42);

    // Another HART must still see the latest value.
    assert(cache.read_byte_for_hart(1, 0, value));
    assert(value == 99);

    std::cout
        << "Per-HART L1-to-L2 dirty eviction test passed!\n";
}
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
    ram.write_byte(16, 55);

    // Modify two private cache lines.
    assert(cache.write_byte_for_hart(0, 0, 99));
    assert(cache.write_byte_for_hart(0, 16, 88));

    // RAM should still contain the original values.
    assert(ram.read_byte(0) == 42);
    assert(ram.read_byte(16) == 55);

    // Flush the dormant HART's cache.
    assert(cache.flush_and_invalidate_hart(0));

    // Modified data must be preserved.
    assert(ram.read_byte(0) == 99);
    assert(ram.read_byte(16) == 88);

    // Both private cache lines must be invalid.
    assert(cache.get_hart_l1(0).find_line(0) == nullptr);
    assert(cache.get_hart_l1(0).find_line(16) == nullptr);

    // Another HART must see the latest values.
    uint8_t value = 0;

    assert(cache.read_byte_for_hart(1, 0, value));
    assert(value == 99);

    assert(cache.read_byte_for_hart(1, 16, value));
    assert(value == 88);

    std::cout
        << "Dormant HART dirty cache invalidation test passed!\n";
}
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

    // Both HARTs cache the same address.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(cache.read_byte_for_hart(1, 0, value));

    // Invalidate only HART 0.
    assert(cache.flush_and_invalidate_hart(0));

    assert(cache.get_hart_l1(0).find_line(0) == nullptr);
    assert(cache.get_hart_l1(1).find_line(0) != nullptr);

    // HART 1 modifies the value.
    assert(cache.write_byte_for_hart(1, 0, 77));

    // Simulate HART 0 accessing memory after restart.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 77);

    std::cout
        << "Dormant HART clean cache and restart test passed!\n";
}
{
    Config config;
    config.cache_levels = 2;
    config.coherency = CoherencyProtocol::Dir;

    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2 = config.l1;
    config.l3 = config.l1;

    Ram ram(256);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);

    assert(cache.write_byte_for_hart(0, 0, 99));

    // Flush HART 0's private L1 and L2 caches.
    assert(cache.flush_and_invalidate_hart(0));

    assert(cache.get_hart_l1(0).find_line(0) == nullptr);
// HART 0's private L2 must also be invalidated.
assert(cache.get_hart_l2(0).find_line(0) == nullptr);

// With two cache levels, modified data must reach RAM.
assert(ram.read_byte(0) == 99);

uint8_t value = 0;

    // Another HART must receive the latest value.
    assert(cache.read_byte_for_hart(1, 0, value));
    assert(value == 99);

    std::cout
        << "Dormant HART multi-level invalidation test passed!\n";
}
{
    // Verify private L2 write-through consistency.
    Config config;
    config.cache_levels = 2;
    config.coherency = CoherencyProtocol::Dir;

    config.l1.type = CacheType::DirectMapped;
    config.l1.size_bytes = 16;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteThrough;

    config.l2.type = CacheType::DirectMapped;
    config.l2.size_bytes = 64;
    config.l2.block_size_exponent = 5;
    config.l2.write_policy = WritePolicy::WriteBack;

    config.l3 = config.l2;

    Ram ram(256);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);
    ram.write_byte(16, 55);

    uint8_t value = 0;

    // Populate HART 0's private caches.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 42);

    // Write-through must update RAM immediately.
    assert(cache.write_byte_for_hart(0, 0, 99));
    assert(ram.read_byte(0) == 99);

    // Private L2 must contain the updated value.
    CacheLevel& private_l2 = cache.get_hart_l2(0);

    CacheLine* l2_line = private_l2.find_line(0);

    assert(l2_line != nullptr);
    assert(l2_line->valid);
    assert(l2_line->mesi != MesiState::Invalid);
    assert(l2_line->data[0] == 99);

    // Force eviction from private L1.
    assert(cache.read_byte_for_hart(0, 16, value));
    assert(value == 55);
    assert(!cache.is_hart_l1_hit(0, 0));

    // Verify that the next access hits private L2.
    assert(cache.hart_access_delay(0, 0) == 2);

    // Reload the updated value from private L2.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 99);

    // Another HART must also see the updated value.
    assert(cache.read_byte_for_hart(1, 0, value));
    assert(value == 99);

    std::cout
        << "Private L2 write-through consistency test passed!\n";
}
{
    // Verify automatic shared L3 allocation.
    Config config;
    config.cache_levels = 3;
    config.coherency = CoherencyProtocol::Dir;

    config.l1.type = CacheType::DirectMapped;
    config.l1.size_bytes = 16;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2.type = CacheType::DirectMapped;
    config.l2.size_bytes = 32;
    config.l2.block_size_exponent = 5;
    config.l2.write_policy = WritePolicy::WriteBack;

    config.l3.type = CacheType::DirectMapped;
    config.l3.size_bytes = 128;
    config.l3.block_size_exponent = 6;
    config.l3.write_policy = WritePolicy::WriteBack;

    Ram ram(256);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);
    ram.write_byte(32, 55);

    uint8_t value = 0;

    // Initially, all cache levels must miss.
    assert(cache.hart_access_delay(0, 0) == 6);
    assert(!cache.read_cached_byte(3, 0, value));

    // A normal HART read must populate all levels.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 42);

    // Verify automatic shared L3 allocation.
    assert(cache.read_cached_byte(3, 0, value));
    assert(value == 42);

    assert(cache.get_hart_l2(0).find_line(0) != nullptr);
    assert(cache.is_hart_l1_hit(0, 0));

    // Another HART should see a shared L3 hit.
    assert(cache.hart_access_delay(1, 0) == 4);

    // Force eviction from private L1 and L2.
    assert(cache.read_byte_for_hart(0, 32, value));
    assert(value == 55);

    assert(!cache.is_hart_l1_hit(0, 0));
    assert(cache.get_hart_l2(0).find_line(0) == nullptr);

    // The original block must remain in shared L3.
    assert(cache.hart_access_delay(0, 0) == 4);

    // Reload the original value through shared L3.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 42);
    assert(cache.hart_access_delay(0, 0) == 0);

    std::cout
        << "Automatic shared L3 allocation test passed!\n";
}
// RAM boundary regression tests.
{
    Config config;
    config.cache_levels = 3;
    config.coherency = CoherencyProtocol::Dir;

    config.l1.type = CacheType::DirectMapped;
    config.l1.size_bytes = 16;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2.type = CacheType::DirectMapped;
    config.l2.size_bytes = 32;
    config.l2.block_size_exponent = 5;
    config.l2.write_policy = WritePolicy::WriteBack;

    config.l3.type = CacheType::DirectMapped;
    config.l3.size_bytes = 128;
    config.l3.block_size_exponent = 6;
    config.l3.write_policy = WritePolicy::WriteBack;

    // Test 1: Incomplete L2 block.
    {
        Ram ram(80);
        CacheHierarchy cache(config, ram);

        ram.write_byte(79, 42);
        uint8_t value = 0;

        assert(cache.read_byte_for_hart(0, 79, value));
        assert(value == 42);

        assert(cache.is_hart_l1_hit(0, 79));
        assert(cache.get_hart_l2(0).find_line(79) == nullptr);

        assert(cache.write_byte_for_hart(0, 79, 99));

        // Force dirty L1 eviction.
        assert(cache.read_byte_for_hart(0, 0, value));
        assert(ram.read_byte(79) == 99);

        assert(cache.read_byte_for_hart(1, 79, value));
        assert(value == 99);

        assert(!cache.read_byte_for_hart(0, 80, value));
        assert(!cache.write_byte_for_hart(0, 80, 100));

        std::cout << "Incomplete L2 boundary test passed!\n";
    }

    // Test 2: Incomplete L1 block.
    {
        Ram ram(83);
        CacheHierarchy cache(config, ram);

        ram.write_byte(82, 42);
        uint8_t value = 0;

        assert(cache.read_byte_for_hart(0, 82, value));
        assert(value == 42);

        assert(!cache.is_hart_l1_hit(0, 82));

        assert(cache.write_byte_for_hart(0, 82, 99));
        assert(ram.read_byte(82) == 99);

        assert(cache.read_byte_for_hart(1, 82, value));
        assert(value == 99);

        assert(!cache.read_byte_for_hart(0, 83, value));
        assert(!cache.write_byte_for_hart(0, 83, 100));

        std::cout << "Incomplete L1 boundary test passed!\n";
    }

    // Test 3: Incomplete L3 block.
    {
        Ram ram(96);
        CacheHierarchy cache(config, ram);

        ram.write_byte(95, 42);
        uint8_t value = 0;

        assert(cache.read_byte_for_hart(0, 95, value));
        assert(value == 42);

        assert(cache.get_hart_l2(0).find_line(95) != nullptr);
        assert(!cache.read_cached_byte(3, 95, value));

        assert(cache.write_byte_for_hart(0, 95, 99));

        // Flush dirty L1 and private L2 data.
        assert(cache.flush_and_invalidate_hart(0));

        assert(ram.read_byte(95) == 99);

        assert(cache.read_byte_for_hart(1, 95, value));
        assert(value == 99);

        assert(!cache.read_byte_for_hart(0, 96, value));
        assert(!cache.write_byte_for_hart(0, 96, 100));

        std::cout << "Incomplete L3 boundary test passed!\n";
    }

    std::cout << "All RAM boundary tests passed!\n";
}
// Automatic private L2 MESI sharing test.
{
    Config config;
    config.cache_levels = 3;
    config.coherency = CoherencyProtocol::Dir;

    config.l1.type = CacheType::DirectMapped;
    config.l1.size_bytes = 64;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2.type = CacheType::DirectMapped;
    config.l2.size_bytes = 128;
    config.l2.block_size_exponent = 5;
    config.l2.write_policy = WritePolicy::WriteBack;

    config.l3.type = CacheType::DirectMapped;
    config.l3.size_bytes = 256;
    config.l3.block_size_exponent = 6;
    config.l3.write_policy = WritePolicy::WriteBack;

    Ram ram(256);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 42);

    uint8_t value = 0;

    // HART 0 reads the address first.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 42);

    CacheLine* h0_l2 =
        cache.get_hart_l2(0).find_line(0);

    assert(h0_l2 != nullptr);
    assert(h0_l2->mesi == MesiState::Exclusive);

    // HART 1 reads the same address.
    assert(cache.read_byte_for_hart(1, 0, value));
    assert(value == 42);

    CacheLine* h1_l2 =
        cache.get_hart_l2(1).find_line(0);

    assert(h1_l2 != nullptr);

    // Both private L2 copies should now be Shared.
    assert(h0_l2->mesi == MesiState::Shared);
    assert(h1_l2->mesi == MesiState::Shared);

    std::cout
        << "Automatic private L2 MESI sharing test passed!\n";
}
// Overlapping dirty-block coherence test.
{
    Config config;
    config.cache_levels = 3;
    config.coherency = CoherencyProtocol::Dir;

    config.l1.type = CacheType::DirectMapped;
    config.l1.size_bytes = 16;
    config.l1.block_size_exponent = 4;
    config.l1.write_policy = WritePolicy::WriteBack;

    config.l2.type = CacheType::DirectMapped;
    config.l2.size_bytes = 64;
    config.l2.block_size_exponent = 5;
    config.l2.write_policy = WritePolicy::WriteBack;

    config.l3.type = CacheType::DirectMapped;
    config.l3.size_bytes = 128;
    config.l3.block_size_exponent = 6;
    config.l3.write_policy = WritePolicy::WriteBack;

    Ram ram(256);
    CacheHierarchy cache(config, ram);

    ram.write_byte(0, 10);
    ram.write_byte(16, 20);
    ram.write_byte(17, 30);

    uint8_t value = 0;

    // HART 0 modifies the first L1 block.
    assert(cache.write_byte_for_hart(0, 0, 99));

    // Access the second L1 block, forcing dirty L1 eviction.
    assert(cache.read_byte_for_hart(0, 16, value));
    assert(value == 20);

    CacheLine* h0_l2 =
        cache.get_hart_l2(0).find_line(0);

    assert(h0_l2 != nullptr);
    assert(h0_l2->dirty);
    assert(h0_l2->data[0] == 99);

    // HART 0 modifies the second L1 block.
    assert(cache.write_byte_for_hart(0, 16, 88));

    // HART 1 modifies another byte in the same L2 block.
    assert(cache.write_byte_for_hart(1, 17, 77));

    // HART 0's overlapping copies should be invalidated.
    assert(!cache.is_hart_l1_hit(0, 16));
    assert(cache.get_hart_l2(0).find_line(0) == nullptr);

    // Verify that none of the modified bytes were lost.
    assert(cache.read_byte_for_hart(1, 0, value));
    assert(value == 99);

    assert(cache.read_byte_for_hart(1, 16, value));
    assert(value == 88);

    assert(cache.read_byte_for_hart(1, 17, value));
    assert(value == 77);

    // Verify that HART 0 also observes the latest values.
    assert(cache.read_byte_for_hart(0, 0, value));
    assert(value == 99);

    assert(cache.read_byte_for_hart(0, 16, value));
    assert(value == 88);

    assert(cache.read_byte_for_hart(0, 17, value));
    assert(value == 77);

    std::cout
        << "Overlapping dirty-block coherence test passed!\n";
}
    return 0;
}
