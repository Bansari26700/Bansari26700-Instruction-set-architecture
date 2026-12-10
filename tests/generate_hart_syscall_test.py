import struct
from pathlib import Path


def addi(rd, rs1, imm):
    return (
        ((imm & 0xFFF) << 20)
        | (rs1 << 15)
        | (rd << 7)
        | 0x13
    )


# ECALL instruction.
ECALL = 0x00000073

# NOP instruction.
NOP = 0x00000013

# Program entry addresses.
entry = 0x100
hart1_entry = 0x140

# HART 0 program.
instructions = [
    # Start HART 1.
    addi(10, 0, 1),            # a0 = target HART ID
    addi(11, 0, hart1_entry),  # a1 = entry PC
    addi(12, 0, 66),           # a2 = 'B'
    addi(17, 0, 0x20),         # a7 = START_HART
    ECALL,

    # Stop HART 0.
    addi(10, 0, 0),
    addi(17, 0, 0x21),         # a7 = STOP_HART
    ECALL,
]

# Pad the program until HART 1's entry address.
while entry + len(instructions) * 4 < hart1_entry:
    instructions.append(NOP)

# HART 1 program.
instructions.extend([
    # Print the argument received from HART 0.
    addi(17, 0, 0x10),         # a7 = PUTCHAR
    ECALL,                    # Print 'B'

    # Stop HART 1.
    addi(10, 0, 1),
    addi(17, 0, 0x21),         # a7 = STOP_HART
    ECALL,
])

# Convert instructions to little-endian binary.
code = b"".join(
    struct.pack("<I", inst)
    for inst in instructions
)

segment_offset = 0x100

# ELF32 header.
elf_header = struct.pack(
    "<16sHHIIIIIHHHHHH",
    b"\x7fELF" + bytes([1, 1, 1, 0]) + bytes(8),
    2,          # Executable
    243,        # RISC-V
    1,          # ELF version
    entry,
    52,         # Program header offset
    0,
    0,
    52,         # ELF header size
    32,         # Program header size
    1,          # Number of program headers
    0, 0, 0,
)

# Loadable program segment.
program_header = struct.pack(
    "<IIIIIIII",
    1,                 # PT_LOAD
    segment_offset,
    entry,
    entry,
    len(code),
    len(code),
    5,                 # Read + execute
    0x100,
)

# Write the ELF file.
output = Path(__file__).parent / "test_hart_syscalls.elf"

with output.open("wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(segment_offset - f.tell()))
    f.write(code)

print(f"Created {output}")
