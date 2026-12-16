// sample_arm64.s - AArch64 (ARM64) Linux, GNU assembler syntax, AAPCS64.
//
// Lifting exercise for the Assembly -> C++20 profile (ARM flavour). Each
// routine takes its arguments in x0-x2 and returns its result in x0:
//   sum_array      signed sum with post-indexed loads, cbz for empty input
//   max_array      signed maximum with cmp + csel
//   gcd            Euclid's algorithm with udiv + msub (remainder)
//   checksum       ror/eor rolling hash over bytes (ldrb post-index)
//   records_total  array of 16-byte structs via [base, #offset] loads + madd
//   bit_stats      clz / rbit / and with a mask (bitwise logic)
//   print_unsigned decimal output via the write syscall (svc #0, x8 = 64)
//
// Build & run (Linux on ARM64, or x86-64 with binutils-aarch64-linux-gnu + qemu-user):
//   aarch64-linux-gnu-as sample_arm64.s -o sample.o && aarch64-linux-gnu-ld sample.o -o sample
//   qemu-aarch64 ./sample        # or ./sample on an ARM64 machine

        .arch   armv8-a
        .data
values:     .xword  12, 7, 42, 3, 19, 25, 8, 31
        .equ    COUNT, (. - values) / 8
message:    .ascii  "VULCAN"
        .equ    MESSAGE_LEN, . - message

// struct Record { uint32_t id; uint32_t quantity; uint64_t unit_price; }  (16 bytes)
records:
        .word   1, 3
        .xword  250
        .word   2, 10
        .xword  75
        .word   3, 0
        .xword  9999
        .equ    RECORD_COUNT, (. - records) / 16

sum_label:      .ascii  "sum: "
max_label:      .ascii  "max: "
gcd_label:      .ascii  "gcd: "
hash_label:     .ascii  "checksum: "
record_label:   .ascii  "records: "
bits_label:     .ascii  "bit stats: "
empty_label:    .ascii  "empty sum: "

        .bss
buffer: .skip   32

        .text
        .global _start

// int64_t sum_array(const int64_t* data /* x0 */, uint64_t count /* x1 */)
sum_array:
        mov     x2, xzr
        cbz     x1, 2f
1:      ldr     x3, [x0], #8            // load then advance the pointer
        add     x2, x2, x3
        subs    x1, x1, #1
        b.ne    1b
2:      mov     x0, x2
        ret

// int64_t max_array(const int64_t* data /* x0 */, uint64_t count /* x1 >= 1 */)
max_array:
        ldr     x2, [x0]
        mov     x3, #1
1:      cmp     x3, x1
        b.ge    2f
        ldr     x4, [x0, x3, lsl #3]    // data[x3]
        cmp     x4, x2
        csel    x2, x4, x2, gt
        add     x3, x3, #1
        b       1b
2:      mov     x0, x2
        ret

// uint64_t gcd(uint64_t a /* x0 */, uint64_t b /* x1 */)
gcd:
        cbz     x1, 2f
1:      udiv    x2, x0, x1
        msub    x2, x2, x1, x0          // x2 = a - (a / b) * b = a % b
        mov     x0, x1
        mov     x1, x2
        cbnz    x1, 1b
2:      ret

// uint32_t checksum(const uint8_t* bytes /* x0 */, uint64_t length /* x1 */)
checksum:
        movz    w2, #0x9dc5
        movk    w2, #0x811c, lsl #16    // w2 = 0x811c9dc5
        cbz     x1, 2f
1:      ldrb    w3, [x0], #1
        ror     w2, w2, #27             // rotate left by 5
        eor     w2, w2, w3
        subs    x1, x1, #1
        b.ne    1b
2:      mov     w0, w2
        ret

// uint64_t records_total(const Record* records /* x0 */, uint64_t count /* x1 */)
records_total:
        mov     x2, xzr
        cbz     x1, 3f
1:      ldr     w3, [x0, #4]            // quantity
        cbz     w3, 2f
        ldr     x4, [x0, #8]            // unit_price
        madd    x2, x3, x4, x2          // total += quantity * unit_price
2:      add     x0, x0, #16             // next record
        subs    x1, x1, #1
        b.ne    1b
3:      mov     x0, x2
        ret

// uint64_t bit_stats(uint64_t value /* x0 */): leading zeros + (trailing zeros << 8)
bit_stats:
        clz     x1, x0
        rbit    x2, x0
        clz     x2, x2
        and     x2, x2, #0xff
        orr     x0, x1, x2, lsl #8
        ret

// void write_bytes(const char* ptr /* x1 */, uint64_t len /* x2 */)
write_bytes:
        mov     x0, #1                  // stdout
        mov     x8, #64                 // write
        svc     #0
        ret

// void print_unsigned(uint64_t value /* x0 */): decimal + '\n'
print_unsigned:
        adrp    x1, buffer
        add     x1, x1, :lo12:buffer
        add     x1, x1, #31
        mov     w2, #10
        strb    w2, [x1]
        mov     x3, #10
1:      udiv    x4, x0, x3
        msub    x5, x4, x3, x0          // digit = value % 10
        add     w5, w5, #'0'
        strb    w5, [x1, #-1]!          // pre-decrement store
        mov     x0, x4
        cbnz    x0, 1b
        adrp    x2, buffer
        add     x2, x2, :lo12:buffer
        add     x2, x2, #32
        sub     x2, x2, x1
        b       write_bytes             // tail call

.macro report label, len, value_reg
        mov     x19, \value_reg
        adrp    x1, \label
        add     x1, x1, :lo12:\label
        mov     x2, #\len
        bl      write_bytes
        mov     x0, x19
        bl      print_unsigned
.endm

_start:
        adrp    x20, values
        add     x20, x20, :lo12:values

        mov     x0, x20
        mov     x1, #COUNT
        bl      sum_array
        report  sum_label, 5, x0

        mov     x0, x20
        mov     x1, #COUNT
        bl      max_array
        report  max_label, 5, x0

        mov     x0, #84
        mov     x1, #36
        bl      gcd
        report  gcd_label, 5, x0

        adrp    x0, message
        add     x0, x0, :lo12:message
        mov     x1, #MESSAGE_LEN
        bl      checksum
        report  hash_label, 10, x0

        adrp    x0, records
        add     x0, x0, :lo12:records
        mov     x1, #RECORD_COUNT
        bl      records_total
        report  record_label, 9, x0

        mov     x0, #0x00f0
        bl      bit_stats
        report  bits_label, 11, x0

        mov     x0, x20
        mov     x1, xzr                 // empty input
        bl      sum_array
        report  empty_label, 11, x0

        mov     x0, xzr
        mov     x8, #93                 // exit
        svc     #0
