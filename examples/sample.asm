; sample.asm - x86-64 Linux, NASM (Intel) syntax, System V calling convention.
;
; Lifting exercise for the Assembly -> C++20 profile. Each routine is a
; separate function with parameters in rdi/rsi and the result in rax:
;   sum_array      signed 64-bit sum, handles count == 0 (empty input)
;   max_array      signed maximum with jle/jg (signed compares)
;   count_even     bit test on the low bit
;   popcount_all   manual bit counting with shr/and in a nested loop
;   checksum       rol/xor rolling hash over bytes (movzx, byte loads)
;   records_total  array of 16-byte structs: [base + index*16 + offset]
;   print_signed / print_hex   decimal and hexadecimal output via sys_write
;
; Build & run on Linux:
;   nasm -f elf64 sample.asm -o sample.o && ld sample.o -o sample && ./sample

        bits 64
        default rel

section .data
values:     dq 12, -7, 42, 3, -17, 25, 8, 31
count:      equ ($ - values) / 8
message:    db "VULCAN"
message_len: equ $ - message

; struct Record { uint32_t id; uint32_t quantity; uint64_t unit_price; }  (16 bytes)
records:    dd 1, 3
            dq 250
            dd 2, 10
            dq 75
            dd 3, 0
            dq 9999
            dd 4, 7
            dq 120
record_count: equ ($ - records) / 16

sum_label:      db "sum: "
max_label:      db "max: "
even_label:     db "evens: "
bits_label:     db "bits: "
hash_label:     db "checksum: 0x"
record_label:   db "records: "
empty_label:    db "empty sum: "
hex_digits:     db "0123456789abcdef"

section .bss
buffer:     resb 32

section .text
global _start

; sum_array(rdi = const int64_t* data, rsi = count) -> rax
sum_array:
        xor     eax, eax
        test    rsi, rsi
        jz      .done
.loop:
        add     rax, [rdi]
        add     rdi, 8
        dec     rsi
        jnz     .loop
.done:
        ret

; max_array(rdi = const int64_t* data, rsi = count >= 1) -> rax
max_array:
        mov     rax, [rdi]
        mov     rcx, 1
.loop:
        cmp     rcx, rsi
        jge     .done
        mov     rdx, [rdi + rcx*8]
        cmp     rdx, rax
        jle     .next
        mov     rax, rdx
.next:
        inc     rcx
        jmp     .loop
.done:
        ret

; count_even(rdi = const int64_t* data, rsi = count) -> rax
count_even:
        xor     eax, eax
        xor     ecx, ecx
.loop:
        cmp     rcx, rsi
        jae     .done
        test    byte [rdi + rcx*8], 1
        jnz     .odd
        inc     rax
.odd:
        inc     rcx
        jmp     .loop
.done:
        ret

; popcount_all(rdi = const uint64_t* data, rsi = count) -> rax
popcount_all:
        xor     eax, eax
        xor     ecx, ecx
.outer:
        cmp     rcx, rsi
        jae     .done
        mov     rdx, [rdi + rcx*8]
.inner:
        test    rdx, rdx
        jz      .next
        mov     r8, rdx
        and     r8, 1
        add     rax, r8
        shr     rdx, 1
        jmp     .inner
.next:
        inc     rcx
        jmp     .outer
.done:
        ret

; checksum(rdi = const uint8_t* bytes, rsi = length) -> eax (uint32_t)
checksum:
        mov     eax, 0x811c9dc5
.loop:
        test    rsi, rsi
        jz      .done
        movzx   edx, byte [rdi]
        rol     eax, 5
        xor     eax, edx
        inc     rdi
        dec     rsi
        jmp     .loop
.done:
        ret

; records_total(rdi = const Record* records, rsi = count) -> rax
; sums quantity * unit_price, skipping records whose quantity is zero
records_total:
        xor     eax, eax
        xor     ecx, ecx
.loop:
        cmp     rcx, rsi
        jae     .done
        mov     rdx, rcx
        shl     rdx, 4                  ; index * sizeof(Record)
        mov     r8d, [rdi + rdx + 4]    ; quantity (zero-extended)
        test    r8d, r8d
        jz      .next
        imul    r8, [rdi + rdx + 8]     ; * unit_price
        add     rax, r8
.next:
        inc     rcx
        jmp     .loop
.done:
        ret

; write_bytes(rsi = ptr, rdx = len)
write_bytes:
        mov     eax, 1                  ; sys_write
        mov     edi, 1                  ; stdout
        syscall
        ret

; print_signed(rdi = int64_t value): decimal with leading '-' and trailing '\n'
print_signed:
        mov     rax, rdi
        lea     rsi, [buffer + 31]
        mov     byte [rsi], 10
        mov     r9, rax                 ; remember the sign
        test    rax, rax
        jns     .convert
        neg     rax
.convert:
        mov     rcx, 10
.digit:
        xor     edx, edx
        div     rcx                     ; rax = quotient, rdx = remainder
        add     dl, '0'
        dec     rsi
        mov     [rsi], dl
        test    rax, rax
        jnz     .digit
        test    r9, r9
        jns     .emit
        dec     rsi
        mov     byte [rsi], '-'
.emit:
        lea     rdx, [buffer + 32]
        sub     rdx, rsi
        jmp     write_bytes             ; tail call

; print_hex(rdi = uint32_t value): 8 lowercase hex digits and '\n'
print_hex:
        lea     rsi, [buffer + 8]
        mov     byte [rsi], 10
        mov     ecx, 8
        lea     r8, [hex_digits]
.nibble:
        mov     eax, edi
        and     eax, 0xf
        mov     al, [r8 + rax]
        dec     rsi
        mov     [rsi], al
        shr     edi, 4
        dec     ecx
        jnz     .nibble
        mov     edx, 9
        jmp     write_bytes

%macro report 3                         ; label, label_len, printer
        lea     rsi, [%1]
        mov     edx, %2
        call    write_bytes
        mov     rdi, rbx
        call    %3
%endmacro

_start:
        lea     rdi, [values]
        mov     esi, count
        call    sum_array
        mov     rbx, rax
        report  sum_label, 5, print_signed

        lea     rdi, [values]
        mov     esi, count
        call    max_array
        mov     rbx, rax
        report  max_label, 5, print_signed

        lea     rdi, [values]
        mov     esi, count
        call    count_even
        mov     rbx, rax
        report  even_label, 7, print_signed

        lea     rdi, [values]
        mov     esi, count
        call    popcount_all
        mov     rbx, rax
        report  bits_label, 6, print_signed

        lea     rdi, [message]
        mov     esi, message_len
        call    checksum
        mov     ebx, eax
        report  hash_label, 12, print_hex

        lea     rdi, [records]
        mov     esi, record_count
        call    records_total
        mov     rbx, rax
        report  record_label, 9, print_signed

        lea     rdi, [values]
        xor     esi, esi                ; empty input
        call    sum_array
        mov     rbx, rax
        report  empty_label, 11, print_signed

        mov     eax, 60                 ; sys_exit
        xor     edi, edi
        syscall
