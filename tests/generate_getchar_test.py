import struct

# RISC-V instructions:
# addi a7, zero, 17    -> getchar syscall
# ecall
# addi a7, zero, 16    -> putchar syscall
# ecall
# addi a0, zero, 0     -> exit code 0
# addi a7, zero, 0     -> exit syscall
# ecall

instructions = [
    0x01100893,
    0x00000073,
    0x01000893,
    0x00000073,
    0x00000513,
    0x00000893,
    0x00000073,
]

code = b"".join(struct.pack("<I", instruction) for instruction in instructions)

# ELF header
elf_header = struct.pack(
    "<16sHHIIIIIHHHHHH",
    b"\x7fELF" + bytes([1, 1, 1, 0]) + bytes(8),
    2,          # Executable
    243,        # RISC-V
    1,          # ELF version
    0x10000,    # Entry point
    52,         # Program header offset
    0, 0,
    52,         # ELF header size
    32,         # Program header size
    1,          # Number of program headers
    0, 0, 0
)

# PT_LOAD program header
program_header = struct.pack(
    "<IIIIIIII",
    1,          # PT_LOAD
    0x1000,     # File offset
    0x10000,    # Virtual address
    0x10000,    # Physical address
    len(code),  # File size
    len(code),  # Memory size
    5,          # Read + execute
    0x1000
)

with open("tests/test_getchar.elf", "wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(0x1000 - 84))
    f.write(code)

print("Created tests/test_getchar.elf")