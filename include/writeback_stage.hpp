#pragma once

#include "hart.hpp"
#include "machine.hpp"

class WritebackStage {
public:
    void process(Hart& hart, Machine& machine);
};