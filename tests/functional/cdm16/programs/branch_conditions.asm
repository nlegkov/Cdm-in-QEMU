asect 0
dc main, 0

asect 0x80
main:
    ldi r0, 0xf
    stps r0

    bhs carry_set
    halt
carry_set:
    blo fail
    bmi negative
    halt
negative:
    bpl fail
    bvs overflow
    halt
overflow:
    bvc fail
    bhi fail
    bls lower_or_same
    halt

lower_or_same:
    ldi r0, 0x8
    stps r0
    bhi higher
    halt
higher:
    bls fail
    ldi r0, 0
    stps r0
    blo carry_clear
    halt
carry_clear:
    bhs fail
    bpl nonnegative
    halt
nonnegative:
    bmi fail
    bvc no_overflow
    halt
no_overflow:
    bvs fail
    ldi r1, 1
fail:
    halt
end.
