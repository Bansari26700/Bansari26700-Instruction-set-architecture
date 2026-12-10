import struct
from pathlib import Path


def addi(rd, rs1, imm):
    return (
        ((imm & 0xFFF) << 20)
        | (rs1 << 15)
        | (rd << 7)
        | 0x13
    )


def lui(rd, imm):
    return (
        ((imm & 0xFFFFF) << 12)
        | (rd << 7)
        | 0x37
    )


def multiply(rd, rs1, rs2, funct3):
    return (
        (0x01 << 25)
        | (rs2 << 20)
        | (rs1 << 15)
        | (funct3 << 12)
        | (rd << 7)
        | 0x33
    )


def branch(rs1, rs2, offset, funct3):
    imm = offset & 0x1FFF

    return (
        (((imm >> 12) & 1) << 31)
        | (((imm >> 5) & 0x3F) << 25)
        | (rs2 << 20)
        | (rs1 << 15)
        | (funct3 << 12)
        | (((imm >> 1) & 0xF) << 8)
        | (((imm >> 11) & 1) << 7)
        | 0x63
    )


ECALL = 0x00000073
NOP = 0x00000013
JUMP_FOREVER = 0x0000006F

ENTRY = 0x100
instructions = []


def emit(*words):
    instructions.extend(words)


def load_constant(rd, value):
    value &= 0xFFFFFFFF

    upper = ((value + 0x800) >> 12) & 0xFFFFF
    lower = value & 0xFFF

    if lower >= 0x800:
        lower -= 0x1000

    emit(
        lui(rd, upper),
        addi(rd, rd, lower),
    )


def check_equal(rs1, rs2):
    emit(
        branch(rs1, rs2, 16, 0),

        # Exit with code 1 if the result is incorrect.
        addi(10, 0, 1),
        addi(17, 0, 0),
        ECALL,
    )


def check_multiply(funct3, a, b, expected):
    load_constant(5, a)
    load_constant(6, b)

    emit(multiply(7, 5, 6, funct3))

    load_constant(8, expected)
    check_equal(7, 8)


# ------------------------------------------
# 1. Standard MUL.
# ------------------------------------------

check_multiply(0, 6, 7, 42)
check_multiply(0, 0xFFFFFFFF, 2, 0xFFFFFFFE)


# ------------------------------------------
# 2. MULH: signed x signed.
# ------------------------------------------

check_multiply(1, 6, 7, 0)
check_multiply(1, 0xFFFFFFFF, 2, 0xFFFFFFFF)
check_multiply(1, 0x80000000, 2, 0xFFFFFFFF)
check_multiply(1, 0x80000000, 0x80000000, 0x40000000)
check_multiply(1, 0xFFFFFFFF, 0xFFFFFFFF, 0)
check_multiply(1, 0, 0xFFFFFFFF, 0)


# ------------------------------------------
# 3. MULHSU: signed x unsigned.
# ------------------------------------------

check_multiply(2, 6, 7, 0)
check_multiply(2, 0xFFFFFFFF, 2, 0xFFFFFFFF)
check_multiply(2, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF)
check_multiply(2, 0x80000000, 0xFFFFFFFF, 0x80000000)
check_multiply(2, 2, 0xFFFFFFFF, 1)
check_multiply(2, 0, 0xFFFFFFFF, 0)


# ------------------------------------------
# 4. MULHU: unsigned x unsigned.
# ------------------------------------------

check_multiply(3, 6, 7, 0)
check_multiply(3, 0xFFFFFFFF, 2, 1)
check_multiply(3, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFE)
check_multiply(3, 0x80000000, 2, 1)
check_multiply(3, 0x80000000, 0x80000000, 0x40000000)
check_multiply(3, 0, 0xFFFFFFFF, 0)


# ------------------------------------------
# 5. Print M and exit successfully.
# ------------------------------------------

emit(
    addi(10, 0, 77),
    addi(17, 0, 0x10),
    ECALL,

    addi(10, 0, 0),
    addi(17, 0, 0),
    ECALL,

    JUMP_FOREVER,
)

emit(*([NOP] * 8))


# ------------------------------------------
# 6. Construct initialized memory.
# ------------------------------------------

image = bytearray(0x1000)

code = b"".join(
    struct.pack("<I", inst)
    for inst in instructions
)

assert ENTRY + len(code) <= len(image)

image[ENTRY:ENTRY + len(code)] = code


# ------------------------------------------
# 7. Construct ELF32 file.
# ------------------------------------------

segment_offset = 0x1000

elf_header = struct.pack(
    "<16sHHIIIIIHHHHHH",
    b"\x7fELF" + bytes([1, 1, 1, 0]) + bytes(8),
    2, 243, 1, ENTRY,
    52, 0, 0, 52, 32, 1, 0, 0, 0
)

program_header = struct.pack(
    "<IIIIIIII",
    1,
    segment_offset,
    0,
    0,
    len(image),
    len(image),
    7,
    0x1000
)

output = (
    Path(__file__).parent / "test_final_multiply.elf"
)

with output.open("wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(segment_offset - f.tell()))
    f.write(image)

print(f"Created {output}")
print(f"Instructions: {len(instructions)}")
print("Multiplication checks: 20")
print("Expected output: M")
print("Expected exit code: 0")