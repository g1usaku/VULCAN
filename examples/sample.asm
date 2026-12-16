; sample.asm - x86-64 Linux, NASM syntax.
; Sums a table of 64-bit integers, finds the maximum, and prints both in decimal.
;
; Build & run on Linux:
;   nasm -f elf64 sample.asm -o sample.o && ld sample.o -o sample && ./sample

        bits 64
        default rel

section .data
values:     dq 12, 7, 42, 3, 19, 25, 8, 31
count:      equ ($ - values) / 8
sum_label:  db "sum: "
sum_len:    equ $ - sum_label
max_label:  db "max: "
max_len:    equ $ - max_label

section .bss
buffer:     resb 32

section .text
global _start

; print_number(rdi = unsigned value) - writes the value in decimal plus '\n'
print_number:
        lea     rsi, [buffer + 31]
        mov     byte [rsi], 10          ; trailing newline
        mov     rax, rdi
        mov     rcx, 10
.digit:
        xor     rdx, rdx
        div     rcx                     ; rax = rax / 10, rdx = remainder
        add     dl, '0'
        dec     rsi
        mov     [rsi], dl
        test    rax, rax
        jnz     .digit
        lea     rdx, [buffer + 32]
        sub     rdx, rsi                ; length
        mov     rax, 1                  ; sys_write
        mov     rdi, 1                  ; stdout
        syscall
        ret

; write_label(rsi = ptr, rdx = len)
write_label:
        mov     rax, 1
        mov     rdi, 1
        syscall
        ret

_start:
        xor     rbx, rbx                ; sum
        mov     r12, [values]           ; max
        xor     rcx, rcx                ; index
.loop:
        cmp     rcx, count
        jge     .done
        mov     rax, [values + rcx*8]
        add     rbx, rax
        cmp     rax, r12
        jle     .next
        mov     r12, rax
.next:
        inc     rcx
        jmp     .loop
.done:
        lea     rsi, [sum_label]
        mov     rdx, sum_len
        call    write_label
        mov     rdi, rbx
        call    print_number

        lea     rsi, [max_label]
        mov     rdx, max_len
        call    write_label
        mov     rdi, r12
        call    print_number

        mov     rax, 60                 ; sys_exit
        xor     rdi, rdi
        syscall
