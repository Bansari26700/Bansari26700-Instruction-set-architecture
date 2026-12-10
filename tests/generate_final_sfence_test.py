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


def lw(rd, rs1, imm):
    return (
        ((imm & 0xFFF) << 20)
        | (rs1 << 15)
        | (2 << 12)
        | (rd << 7)
        | 0x03
    )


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


def csrrw(rd, csr, rs1):
    return (
        (csr << 20)
        | (rs1 << 15)
        | (1 << 12)
        | (rd << 7)
        | 0x73
    )


def branch(rs1, rs2, offset, funct3):
    assert offset % 2 == 0
    assert -4096 <= offset <= 4094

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
SFENCE_VMA = 0x12000073
NOP = 0x00000013
JUMP_FOREVER = 0x0000006F

ENTRY = 0x100

instructions = []


def emit(*words):
    instructions.extend(words)


def check_equal(rs1, rs2):
    # Skip the failure path if the values match.
    emit(
        branch(rs1, rs2, 16, 0),

        # EXIT with code 1 on failure.
        addi(10, 0, 1),
        addi(17, 0, 0),
        ECALL,
    )

# Create the root page table at 0x1000.
emit(
    lui(6, 0x1),
    lui(7, 0x1),
    addi(7, 7, -2047),
    sw(7, 6, 0),
)

# Create the executable page mapping at 0x2000.
emit(
    lui(6, 0x2),
    addi(7, 0, 0x4B),
    sw(7, 6, 0),
)
# Map virtual 0x2000 to physical 0x2000.
# Allow page-table updates while Sv32 is enabled.
emit(
    lui(7, 0x1),
    addi(7, 7, -1849),
    sw(7, 6, 8),
)
# Map virtual 0x4000 to physical 0x3000.
emit(
    lui(7, 0x1),
    addi(7, 7, -825),
    sw(7, 6, 16),
)
# ------------------------------------------
# 1. Enable Sv32.
# ------------------------------------------

emit(
    lui(5, 0x80000),
    addi(5, 5, 1),

    # SATP = 0x80000001.
    csrrw(0, 0x180, 5),
)


# ------------------------------------------
# 2. Read virtual address 0x4000.
# ------------------------------------------

emit(
    lui(6, 0x4),
    lw(7, 6, 0),
    addi(8, 0, 42),
)

check_equal(7, 8)


# ------------------------------------------
# 3. Write 99 to virtual address 0x4000.
# ------------------------------------------

emit(
    addi(8, 0, 99),
    sw(8, 6, 0),
    lw(7, 6, 0),
)

check_equal(7, 8)

# ------------------------------------------
# SFENCE.VMA: Change an active page mapping.
# ------------------------------------------

emit(
    # Address of the second-level page table.
    lui(9, 0x2),

    # New PTE: virtual 0x4000 -> physical 0x4000.
    lui(11, 0x1),
    addi(11, 11, 0xC7),

    # Update the page-table entry.
    sw(11, 9, 16),

    # Invalidate cached address translations.
    SFENCE_VMA,

    # Read through the updated mapping.
    lui(6, 0x4),
    lw(7, 6, 0),
    addi(8, 0, 77),
)

check_equal(7, 8)
# ------------------------------------------
# 4. Disable Sv32 and verify physical RAM.
# ------------------------------------------

emit(
    csrrw(0, 0x180, 0),

    # Physical address 0x3000.
    lui(6, 0x3),
    lw(7, 6, 0),
    addi(8, 0, 99),
)

check_equal(7, 8)


# ------------------------------------------
# 5. Print S and exit successfully.
# ------------------------------------------

emit(
    addi(10, 0, 86),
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

image = bytearray(0x5000)

code = b"".join(
    struct.pack("<I", inst)
    for inst in instructions
)

image[ENTRY:ENTRY + len(code)] = code

# Initialize physical data to 42.
struct.pack_into("<I", image, 0x3000, 42)
# Initialize the remapped physical page.
struct.pack_into("<I", image, 0x4000, 77)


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

output = Path(__file__).parent / "test_final_sfence.elf"

with output.open("wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(segment_offset - f.tell()))
    f.write(image)

print(f"Created {output}")
print(f"Instructions: {len(instructions)}")
print("SATP: 0x80000001")
print("Expected output: V")
print("Expected exit code: 0")