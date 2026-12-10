#pragma once

#include "hart.hpp"
#include "memory_seam.hpp"

// Memory stage processes LOAD and STORE instructions.
// It reads EX/MEM and prepares the result for MEM/WB.
class MemoryStage {
public:
    void process(Hart& hart, MemorySeam& memory);
};