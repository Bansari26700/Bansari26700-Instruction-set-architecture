import struct
from pathlib import Path

instructions = [
    # GETCHAR: read input into a0.
    0x01100893,  # addi a7, zero, 0x11
    0x00000073,  # ecall

    # Immediately use the GETCHAR return value.
    0x00150513,  # addi a0, a0, 1

    # PUTCHAR: print the modified character.
    0x01000893,  # addi a7, zero, 0x10
    0x00000073,  # ecall

    # EXIT with status 0.
    0x00000513,  # addi a0, zero, 0
    0x00000893,  # addi a7, zero, 0
    0x00000073,  # ecall
]

# Convert instructions into binary.
code = b"".join(
    struct.pack("<I", instruction)
    for instruction in instructions
)

# ELF32 header.
elf_header = struct.pack(
    "<16sHHIIIIIHHHHHH",
    b"\x7fELF" + bytes([1, 1, 1, 0]) + bytes(8),
    2,
    243,
    1,
    0x10000,
    52,
    0,
    0,
    52,
    32,
    1,
    0,
    0,
    0,
)

# Loadable program segment.
program_header = struct.pack(
    "<IIIIIIII",
    1,
    0x1000,
    0x10000,
    0x10000,
    len(code),
    len(code),
    5,
    0x1000,
)

# Generate the ELF file.
output = Path(__file__).parent / "test_ecall_dependency.elf"

with output.open("wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(0x1000 - f.tell()))
    f.write(code)

print(f"Created {output}")