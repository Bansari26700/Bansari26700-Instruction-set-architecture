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
JUMP_FOREVER = 0x0000006F

entry = 0x100
hart1_entry = 0x140

# HART 0 starts HART 1 and runs forever.
instructions = [
    addi(10, 0, 1),
    addi(11, 0, hart1_entry),
    addi(12, 0, 42),
    addi(17, 0, 0x20),
    ECALL,
    JUMP_FOREVER,
]

# Pad the program to HART 1's entry address.
while entry + len(instructions) * 4 < hart1_entry:
    instructions.append(NOP)

# HART 1 exits the entire machine with status 42.
instructions.extend([
    addi(17, 0, 0),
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

output = Path(__file__).parent / "test_machine_exit.elf"

with output.open("wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(segment_offset - f.tell()))
    f.write(code)

print(f"Created {output}")