; Test card for the TG16 core: scrolling background, 64 sprites, sound, pad. GPL-2.0-or-later
	.setcpu "HuC6280"
	.segment "CODE"
VDC = $0000
VCE = $0400
PSG = $0800
JOY = $1000
f = $20
ptr = $22
t = $24
pad = $26
px = $27
.macro reg r, v
	st0 #r
	st1 #<(v)
	st2 #>(v)
.endmacro
reset:	sei
	csh
	cld
	lda #$ff
	tam #$01
	lda #$f8
	tam #$02
	ldx #$ff
	txs
	lda #7
	sta $1402
	stz f
	stz f+1
	stz px
	reg 5, $0000
	reg 6, 0
	reg 7, 0
	reg 8, 0
	reg 9, $0010
	reg 10, $0202
	reg 11, $041f
	reg 12, $0f02
	reg 13, $00ef
	reg 14, $0003
	reg 15, $0000
	lda #0
	sta VCE
; map: 64x32 entries, tiles 256..271
	reg 0, 0
	st0 #2
	ldy #8
	ldx #0
@m:	txa
	and #15
	sta a:VDC+2
	lda #1
	sta a:VDC+3
	inx
	bne @m
	dey
	bne @m
; tiles at $1000, 16 of them
	reg 0, $1000
	st0 #2
	ldx #0
@t:	txa
	lsr
	eor #$5a
	sta a:VDC+2
	txa
	asl
	sta a:VDC+3
	inx
	bne @t
; sprite pattern at $2000: filled disc
	reg 0, $2000
	st0 #2
	ldy #4
@s0:	ldx #0
@s:	lda disc,x
	sta a:VDC+2
	inx
	lda disc,x
	sta a:VDC+3
	inx
	cpx #32
	bne @s
	dey
	bne @s0
; colours
	stz VCE+2
	stz VCE+3
	ldy #2
	ldx #0
@c:	txa
	asl
	eor #$35
	sta VCE+4
	txa
	and #1
	sta VCE+5
	inx
	bne @c
	dey
	bne @c
; sound channel 0
	stz PSG
	lda #$ee
	sta PSG+1
	lda #0
	sta PSG+4
	ldx #0
@w:	txa
	and #$1f
	sta PSG+6
	inx
	cpx #32
	bne @w
	lda #$9f
	sta PSG+4
	lda #$ff
	sta PSG+5
	reg 5, $00c8
loop:	lda a:VDC
	and #$20
	beq loop
	inc f
	bne @nf
	inc f+1
@nf:
; pad: right moves the background faster
	lda #1
	sta JOY
	lda #3
	sta JOY
	lda #1
	sta JOY
	pha
	pla
	lda JOY
	eor #$0f
	and #2
	beq @np
	inc px
	inc px
@np:	st0 #7
	lda f
	clc
	adc px
	sta a:VDC+2
	stz a:VDC+3
	st0 #8
	lda f
	lsr
	sta a:VDC+2
	stz a:VDC+3
; sprites: 64 entries at $0800
	reg 0, $0800
	st0 #2
	ldx #0
@sp:	txa
	asl
	asl
	clc
	adc f
	and #$ff
	adc #40
	sta a:VDC+2
	lda #0
	adc #0
	sta a:VDC+3
	txa
	asl
	asl
	asl
	clc
	adc f
	adc #32
	sta a:VDC+2
	stz a:VDC+3
	lda #<($2000 / 32)
	sta a:VDC+2
	lda #>($2000 / 32)
	sta a:VDC+3
	txa
	and #15
	ora #$80
	sta a:VDC+2
	stz a:VDC+3
	inx
	cpx #64
	bne @sp
	reg 19, $0800
; melody
	lda f
	and #$1f
	bne @nm
	lda f
	lsr
	lsr
	lsr
	lsr
	lsr
	tax
	lda notes,x
	sta PSG+2
	lda #1
	sta PSG+3
@nm:	jmp loop
irq:	rti
notes:	.byte 170, 120, 80, 30, 80, 120, 30, 80
disc:	.word $07e0,$1ff8,$3ffc,$7ffe,$7ffe,$ffff,$ffff,$ffff,$ffff,$ffff,$ffff,$7ffe,$7ffe,$3ffc,$1ff8,$07e0
	.segment "VEC"
	.word irq, irq, irq, irq, reset
