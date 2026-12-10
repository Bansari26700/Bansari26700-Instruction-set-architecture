
import struct
from pathlib import Path

# RV32I instructions for a simple two-HART shared-memory test.
#
# HART 0 writes 42 to memory address 0x200.
# HART 1 reads the value from address 0x200.
#
# Both HARTs execute the same program, but their HART IDs
# determine which path they take.

def addi(rd, rs1, imm):
    return ((imm & 0xFFF) << 20) | (rs1 << 15) | (rd << 7) | 0x13

def lw(rd, rs1, imm):
    return ((imm & 0xFFF) << 20) | (rs1 << 15) | (2 << 12) | (rd << 7) | 0x03

def sw(rs2, rs1, imm):
    imm &= 0xFFF
    return (
        ((imm >> 5) << 25)
        | (rs2 << 20)
        | (rs1 << 15)
        | (2 << 12)
        | ((imm & 0x1F) << 7)
        | 0x23
    )

def csrrs(rd, csr, rs1=0):
    return (csr << 20) | (rs1 << 15) | (2 << 12) | (rd << 7) | 0x73

def beq(rs1, rs2, offset):
    imm = offset & 0x1FFF

    return (
        (((imm >> 12) & 1) << 31)
        | (((imm >> 5) & 0x3F) << 25)
        | (rs2 << 20)
        | (rs1 << 15)
        | (0 << 12)
        | (((imm >> 1) & 0xF) << 8)
        | (((imm >> 11) & 1) << 7)
        | 0x63
    )

# Entry point: 0x100.
instructions = [
    csrrs(5, 0xF14),       # 0x100: Read HART ID
    addi(6, 0, 0x200),    # 0x104: Shared-memory address
    beq(5, 0, 16),        # 0x108: HART 0 jumps to writer

    # HART 1: Wait until shared memory becomes 42.
    lw(7, 6, 0),          # 0x10C: Read shared memory
    beq(7, 0, -4),        # 0x110: Retry while value is zero
    0x00000073,           # 0x114: Reader ECALL

    # HART 0: Write 42.
    addi(7, 0, 42),       # 0x118: x7 = 42
    sw(7, 6, 0),          # 0x11C: Store 42
    0x00000073,           # 0x120: Writer ECALL
]

code = b"".join(struct.pack("<I", inst) for inst in instructions)

# ELF32 little-endian executable with one loadable segment.
entry = 0x100
segment_offset = 0x100

elf_header = struct.pack(
    "<16sHHIIIIIHHHHHH",
    b"\x7fELF" + bytes([1, 1, 1, 0]) + bytes(8),
    2,          # Executable
    243,        # RISC-V
    1,          # ELF version
    entry,
    52,         # Program header offset
    0,          # Section header offset
    0,
    52,         # ELF header size
    32,         # Program header size
    1,          # One program header
    0, 0, 0,
)

program_header = struct.pack(
    "<IIIIIIII",
    1,                  # PT_LOAD
    segment_offset,
    entry,
    entry,
    len(code),
    len(code),
    5,                  # Read + execute
    0x100,
)

output = Path(__file__).parent / "test_multihart_shared.elf"

with output.open("wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(segment_offset - f.tell()))
    f.write(code)

print(f"Created {output}")
