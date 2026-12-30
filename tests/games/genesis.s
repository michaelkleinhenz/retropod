	.section .start,"ax"
	.long	0x00fffe00, boot
	.rept	62
	.long	trap
	.endr
	.ascii	"SEGA MEGA DRIVE "
	.ascii	"RETROPOD 2026   "
	.ascii	"RETROPOD TEST                                   "
	.ascii	"RETROPOD TEST                                   "
	.ascii	"GM 00000000-00"
	.word	0
	.ascii	"J               "
	.long	0, 0x1ffff, 0xff0000, 0xffffff
	.ascii	"RA"
	.byte	0xf8, 0x20
	.long	0x200001, 0x20ffff
	.space	52, 32
	.ascii	"JUE             "
boot:	move.w	#0x2700,%sr
	jsr	main
trap:	rte
