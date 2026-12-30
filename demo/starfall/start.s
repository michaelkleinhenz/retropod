@ Cartridge header and startup. The header's logo area is left empty.
	.section .start,"ax"
	.arm
	.global _start
_start:	b	boot
	.space	156
	.ascii	"STARFALL\0\0\0\0"
	.ascii	"RPSF"
	.ascii	"00"
	.byte	0x96, 0, 0
	.space	7
	.byte	0, 0x43
	.hword	0
	.space	28
boot:	mov	r0, #0x12
	msr	cpsr_c, r0
	ldr	sp, =0x03007fa0
	mov	r0, #0x1f
	msr	cpsr_c, r0
	ldr	sp, =0x03007f00
	ldr	r0, =__data_lma
	ldr	r1, =__data_start
	ldr	r2, =__data_end
1:	cmp	r1, r2
	ldrlo	r3, [r0], #4
	strlo	r3, [r1], #4
	blo	1b
	ldr	r1, =__bss_start
	ldr	r2, =__bss_end
	mov	r3, #0
2:	cmp	r1, r2
	strlo	r3, [r1], #4
	blo	2b
	ldr	r0, =main
	mov	lr, pc
	bx	r0
3:	b	3b
	.ltorg
	.ascii	"SRAM_V113\0\0\0"
