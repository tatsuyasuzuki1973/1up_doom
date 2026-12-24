@ Program entry for the cabinet's glibc 2.29.  A newer toolchain's crt1.o asks
@ for __libc_start_main@GLIBC_2.34, which the cabinet does not have.
    .syntax unified
    .arm
    .text
    .global _start
    .type _start, %function
_start:
    mov fp, #0
    mov lr, #0
    pop {r1}                @ argc
    mov r2, sp              @ argv
    push {r2}               @ stack_end
    push {r0}               @ rtld_fini
    mov ip, #0
    push {ip}               @ fini
    mov r3, #0              @ init
    ldr r0, =main
    bl __libc_start_main
    bl abort
    .ltorg
    .size _start, .-_start
    .section .note.GNU-stack,"",%progbits
