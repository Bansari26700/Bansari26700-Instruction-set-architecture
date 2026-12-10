import struct
from pathlib import Path


def addi(rd, rs1, imm):
    return (
        ((imm & 0xFFF) << 20)
        | (rs1 << 15)
        | (rd << 7)
        | 0x13
    )
def amoadd_w(rd, rs1, rs2):
    return (
        (rs2 << 20)
        | (rs1 << 15)
        | (2 << 12)
        | (rd << 7)
        | 0x2F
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
def csrr(rd, csr):
    return (
        (csr << 20)
        | (2 << 12)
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
FENCE = 0x0330000F

ENTRY = 0x100
WORKER_ENTRY = 0x300
SHARED_ADDRESS = 0x600
INCREMENTS_PER_HART = 10
EXPECTED_TOTAL = 20

instructions = []


def emit(*words):
    instructions.extend(words)


def pc():
    return ENTRY + len(instructions) * 4


def wait_until_stopped():
    loop_pc = pc()

    emit(
        addi(10, 0, 1),       # Target HART 1
        addi(17, 0, 0x22),    # HART_STATUS
        ECALL,
        addi(5, 0, 1),        # Expected stopped status
    )

    # Repeat until HART_STATUS returns 1.
    emit(branch(10, 5, loop_pc - pc(), 1))


def start_worker(argument):
    emit(
        addi(10, 0, 1),             # a0: HART ID
        addi(11, 0, 0),             # a1: SATP
        addi(12, 0, WORKER_ENTRY),  # a2: Starting PC
        addi(13, 0, argument),      # a3: Argument
        addi(17, 0, 0x20),         # START_HART
        ECALL,
        addi(5, 0, 1),             # Expected success
        branch(10, 5, 16, 0),      # Skip failure on success

        # Exit with code 1 if START_HART fails.
        addi(10, 0, 1),
        addi(17, 0, 0),
        ECALL,
    )
def atomic_increment_loop():
    emit(
        addi(6, 0, SHARED_ADDRESS),
        addi(7, 0, 1),
        addi(8, 0, INCREMENTS_PER_HART),
    )

    loop_pc = pc()

    emit(
    amoadd_w(9, 6, 7),
    FENCE,
    addi(8, 8, -1),
)

    emit(branch(8, 0, loop_pc - pc(), 1))

# All HARTs begin here.
emit(csrr(5, 0xF14))

# HART 0 skips the initial STOP_HART.
emit(branch(5, 0, 16, 0))

# Secondary HARTs stop themselves.
emit(
    addi(17, 0, 0x21),
    ECALL,
    JUMP_FOREVER,
)

# HART 0 waits for HART 1 to stop.
wait_until_stopped()
# Initialize shared memory to zero.
emit(
    addi(6, 0, SHARED_ADDRESS),
    sw(0, 6, 0),
    FENCE,
)

# Start HART 1.
start_worker(0)

# HART 0 performs 100 atomic increments.
atomic_increment_loop()

# Wait for HART 1 to finish.
wait_until_stopped()

# Verify the final shared-memory value.
emit(
    addi(6, 0, SHARED_ADDRESS),
    lw(7, 6, 0),
    addi(8, 0, EXPECTED_TOTAL),
)

# Skip the failure path if the value is correct.
emit(branch(7, 8, 16, 0))

# Exit with code 1 on failure.
emit(
    addi(10, 0, 1),
    addi(17, 0, 0),
    ECALL,
)

# Print A on success.
emit(
    addi(10, 0, 65),
    addi(17, 0, 0x10),
    ECALL,
)

# Exit successfully.
emit(
    addi(10, 0, 0),
    addi(17, 0, 0),
    ECALL,
    JUMP_FOREVER,
)

# Pad to the worker entry address.
assert pc() <= WORKER_ENTRY

while pc() < WORKER_ENTRY:
    emit(NOP)

# HART 1 performs 100 atomic increments.
atomic_increment_loop()

# HART 1 stops itself.
emit(
    addi(17, 0, 0x21),
    ECALL,
    JUMP_FOREVER,
)

# Extra padding after the worker program.
emit(*([NOP] * 8))
# Ensure instructions do not overlap shared memory.
assert pc() <= SHARED_ADDRESS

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
    2, 243, 1, ENTRY,
    52, 0, 0, 52, 32, 1, 0, 0, 0
)

# Loadable program segment.
program_header = struct.pack(
    "<IIIIIIII",
    1, segment_offset, ENTRY, ENTRY,
    len(code), len(code), 5, 0x100
)

output = Path(__file__).parent / "test_final_fence.elf"

with output.open("wb") as f:
    f.write(elf_header)
    f.write(program_header)
    f.write(bytes(segment_offset - f.tell()))
    f.write(code)

print(f"Created {output}")
print(f"Instructions: {len(instructions)}")
print("Expected output: A")
print(f"Expected shared value: {EXPECTED_TOTAL}")
print("Expected exit code: 0")