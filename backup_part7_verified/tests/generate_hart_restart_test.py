import struct
from pathlib import Path


def addi(rd, rs1, imm):
    return (
        ((imm & 0xFFF) << 20)
        | (rs1 << 15)
        | (rd << 7)
        | 0x13
    )


ECALL = 0x00000073
NOP = 0x00000013

entry = 0x100
hart1_entry = 0x200

# HART 0 starts HART 1 with argument A.
instructions = [
    addi(10, 0, 1),
    addi(11, 0, hart1_entry),
    addi(12, 0, 65),
    addi(17, 0, 0x20),
    ECALL,
]

# Allow HART 1 enough cycles to print and stop.
instructions.extend([NOP] * 20)

# Restart HART 1 with argument B.
instructions.extend([
    addi(10, 0, 1),
    addi(11, 0, hart1_entry),
    addi(12, 0, 66),
    addi(17, 0, 0x20),
    ECALL,

    # Stop HART 0.
    addi(10, 0, 0),
    addi(17, 0, 0x21),
    ECALL,
])

# Pad to HART 1's entry point.
assert entry + len(instructions) * 4 <= hart1_entry

while entry + len(instructions) * 4 < hart1_entry:
    instructions.append(NOP)

# HART 1 prints its argument and stops.
instructions.extend([
    addi(17, 0, 0x10),
    ECALL,

    addi(10, 0, 1),
    addi(17, 0, 0x21),
    ECALL,
])

code = b"".join(
    struct.pack("<I", inst)
    for inst in instructions
)

segment_offset = 0x100

elf_header = struct.pack(
    "<16sHHIIIIIHHHHHH",
    b"\x7fELF" + bytes([1, 1, 1, 0]) + bytes(8),
    2, 243, 1, entry,
    52, 0, 0, 52, 32, 1, 0, 0, 0
)

program_header = struct.pack(
    "<IIIIIIII",
    1, segment_offset, entry, entry,
    len(code), len(code), 5, 0x100
)

output = Path(__file__).parent / "test_hart_restart.elf"

with output.open("wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(segment_offset - f.tell()))
    f.write(code)

print(f"Created {output}")
