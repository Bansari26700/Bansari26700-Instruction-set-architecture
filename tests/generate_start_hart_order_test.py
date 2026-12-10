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
hart1_entry = 0x180
hart2_entry = 0x200

# HART 0 starts HART 1.
instructions = [
    addi(10, 0, 1),
    addi(11, 0, hart1_entry),
    addi(12, 0, 0),
    addi(17, 0, 0x20),
    ECALL,

    # Align competing START_HART requests.
    NOP,

    # HART 0 starts HART 2 with argument A.
    addi(10, 0, 2),
    addi(11, 0, hart2_entry),
    addi(12, 0, 65),
    addi(17, 0, 0x20),
    ECALL,

    # Stop HART 0.
    addi(10, 0, 0),
    addi(17, 0, 0x21),
    ECALL,
]

# Pad to HART 1 entry.
assert entry + len(instructions) * 4 <= hart1_entry

while entry + len(instructions) * 4 < hart1_entry:
    instructions.append(NOP)

# HART 1 attempts to start HART 2 with argument B.
instructions.extend([
    addi(10, 0, 2),
    addi(11, 0, hart2_entry),
    addi(12, 0, 66),
    addi(17, 0, 0x20),
    ECALL,

    # Stop HART 1.
    addi(10, 0, 1),
    addi(17, 0, 0x21),
    ECALL,
])

# Pad to HART 2 entry.
assert entry + len(instructions) * 4 <= hart2_entry

while entry + len(instructions) * 4 < hart2_entry:
    instructions.append(NOP)

# HART 2 prints its received argument.
instructions.extend([
    addi(17, 0, 0x10),
    ECALL,

    # Stop HART 2.
    addi(10, 0, 2),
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

output = Path(__file__).parent / "test_start_hart_order.elf"

with output.open("wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(segment_offset - f.tell()))
    f.write(code)

print(f"Created {output}")
