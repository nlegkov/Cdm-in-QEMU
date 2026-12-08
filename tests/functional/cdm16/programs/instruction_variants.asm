asect 0
dc main, 0

asect 0x80
bytes:
    db 0x80, 0x7f

main:
    ldi r0, bytes
    lcb r0, r1
    lcsb r0, r2
    cmp r2, -1
    cmp r1, 0

    ldi r3, 0x8000
    ldi r4, 0x8000
    ldi r5, 0x800c
    stps r5
    bit r3, r4
    bit r3, r1

    ldi r0, 0x0200
    stsp r0
    addsp 6
    addsp -4
    ldi r1, 2
    addsp r1
    ldsp r2
    br call

subroutine:
    ldi r6, 0x1234
    rts

call:
    jsr subroutine
    halt
end.
