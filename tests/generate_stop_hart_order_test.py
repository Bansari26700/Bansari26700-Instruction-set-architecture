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
LOOP = 0x0000006F

entry = 0x100
hart1_entry = 0x200
hart2_entry = 0x300

# HART 0 starts HART 2.
instructions = [
    addi(10, 0, 2),
    addi(11, 0, hart2_entry),
    addi(12, 0, 0),
    addi(17, 0, 0x20),
    ECALL,

    # Start HART 1.
    addi(10, 0, 1),
    addi(11, 0, hart1_entry),
    addi(12, 0, 0),
    addi(17, 0, 0x20),
    ECALL,

    # Align competing STOP_HART requests.
    NOP,

    # Stop HART 2.
    addi(10, 0, 2),
    addi(17, 0, 0x21),
    ECALL,

    # Print return value + 65.
    addi(10, 10, 65),
    addi(17, 0, 0x10),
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

# HART 1 also attempts to stop HART 2.
instructions.extend([
    addi(10, 0, 2),
    addi(17, 0, 0x21),
    ECALL,

    # Print return value + 65.
    addi(10, 10, 65),
    addi(17, 0, 0x10),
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

# HART 2 runs indefinitely until stopped.
instructions.append(LOOP)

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

output = (
    Path(__file__).parent
    / "test_stop_hart_order.elf"
)

with output.open("wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(segment_offset - f.tell()))
    f.write(code)

print(f"Created {output}")
