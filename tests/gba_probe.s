.arm
.global _start
_start:
 b boot
.org 0xa0
.ascii "HOME PROBE  HHOME1"
.org 0xb2
.byte 0x96
.org 0xc0
boot:
 mov r0,#0x04000000
 ldr r1,=0x403
 strh r1,[r0]
 add r0,r0,#0x130
 mov r2,#0x06000000
 ldr r4,=0x7c00
loop:
 ldrh r1,[r0]
 tst r1,#1
 moveq r3,r4
 movne r3,#31
 strh r3,[r2]
 b loop
.ltorg
.org 0x100000
