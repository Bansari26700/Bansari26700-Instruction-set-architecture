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
def jalr(rd, rs1, imm):
    return (
        ((imm & 0xFFF) << 20)
        | (rs1 << 15)
        | (rd << 7)
        | 0x67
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


# Enable Sv32 and jump to virtual address 0x5100.
emit(
    lui(5, 0x80000),
    addi(5, 5, 1),
    csrrw(0, 0x180, 5),

    # x6 = virtual address 0x5100.
    lui(6, 0x5),
    addi(6, 6, 0x100),

    # Jump to the virtual address.
    jalr(0, 6, 0),
)

emit(*([NOP] * 8))


# Program stored at physical address 0x6100.
translated_instructions = [
    # Print F to indicate successful translated fetch.
    addi(10, 0, 70),
    addi(17, 0, 0x10),
    ECALL,

    # Exit successfully.
    addi(10, 0, 0),
    addi(17, 0, 0),
    ECALL,

    JUMP_FOREVER,
]

translated_instructions.extend([NOP] * 8)


# ------------------------------------------
# 6. Construct initialized memory.
# ------------------------------------------

image = bytearray(0x7000)

code = b"".join(
    struct.pack("<I", inst)
    for inst in instructions
)

image[ENTRY:ENTRY + len(code)] = code
# Store the translated program at physical 0x6100.
translated_code = b"".join(
    struct.pack("<I", inst)
    for inst in translated_instructions
)

image[0x6100:0x6100 + len(translated_code)] = translated_code

# Root page table at physical 0x1000.
struct.pack_into("<I", image, 0x1000, 0x801)

# Map virtual code page to physical code page.
struct.pack_into("<I", image, 0x2000, 0x4B)
# Map virtual page 0x5000 to physical page 0x6000.
struct.pack_into(
    "<I",
    image,
    0x2000 + 5 * 4,
    (6 << 10) | 0x4B
)

# Map virtual 0x4000 to physical 0x3000.
struct.pack_into("<I", image, 0x2010, 0xCC7)

# Initialize physical data to 42.
struct.pack_into("<I", image, 0x3000, 42)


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

output = Path(__file__).parent / "test_final_sv32_fetch.elf"

with output.open("wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(segment_offset - f.tell()))
    f.write(image)

print(f"Created {output}")
print(f"Instructions: {len(instructions)}")
print("SATP: 0x80000001")
print("Expected output: F")
print("Expected exit code: 0")