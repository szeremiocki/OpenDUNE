	xdef	_Video_Atari_RunDisplayList
	xdef	_Video_Atari_QueueSpriteBlit
	xdef	_Video_Atari_QueueSpriteGeometry
	xdef	_Video_Atari_QueueTileBlit
	xdef	_Video_Atari_QueueTile
	xdef	_Video_Atari_QueueCpuTile
	xdef	_Video_Atari_QueueMaskedTile
	xdef	_Video_Atari_MaskedTileCode
	xdef	_Video_Atari_QueueMaskedRect
	xdef	_Video_Atari_QueueMonoMaskedRect
	xdef	_Video_Atari_QueueCpuSprite
	xdef	_Video_Atari_QueueCpuFogSprite
	xdef	_Video_Atari_CopyFogMaskRows
	xdef	_Video_Atari_ScrollFwd
	xdef	_Video_Atari_ScrollBack
	xdef	_Video_Atari_QueueCpuBullet
	xdef	_Video_Atari_MaskedRectCode
	xdef	_Video_Atari_BlitTileCode
	xdef	_Video_Atari_BlitPlaneCode
	xdef	_Video_Atari_TileCursorTail
	xdef	_Video_Atari_ConfigureBlitterDestination
	xref	_g_videoDisplayListNext
	xref	_g_videoBlitterTileSetup
	xref	_g_videoBlitterHalftonePattern
	xref	_g_videoTileCursorBlit
	xref	_g_videoTileCursorRestored

; C ABI: stream. Generated commands use a private register ABI and RTS.
_Video_Atari_RunDisplayList:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a0
	jsr	(a0)
	movem.l	(sp)+,d2-d7/a2-a6
	rts

; C ABI: dst, src, positive scanline count, signed byte stride, retained words.
; Load the entire span before storing it: horizontal overlap can go either way.
_Video_Atari_CopyFogMaskRows:
	movem.l	d2-d7/a2-a5,-(sp)
	move.l	44(sp),a1
	move.l	48(sp),a0
	move.w	54(sp),d7
	subq.w	#1,d7
	movea.w	58(sp),a4
	cmpi.w	#14,62(sp)
	bne.s	.wide
.classic:
	movem.l	(a0),d0-d6
	movem.l	d0-d6,(a1)
	adda.l	a4,a0
	adda.l	a4,a1
	dbra	d7,.classic
	bra.s	.done
.wide:
	movem.l	(a0),d0-d6/a2-a3
	movea.w	36(a0),a5
	movem.l	d0-d6/a2-a3,(a1)
	move.w	a5,36(a1)
	adda.l	a4,a0
	adda.l	a4,a1
	dbra	d7,.wide
.done:
	movem.l	(sp)+,d2-d7/a2-a5
	rts

; C ABI: dst, src, positive rows, positive longwords/row, signed gap.
; Backward pointers start one past the right edge. The gap is measured
; from the end of one copy to the starting pointer for the next row.
COPY_SCROLL_ROWS macro
	movem.l	d2-d3/a2,-(sp)
	movea.l	16(sp),a1
	movea.l	20(sp),a0
	move.w	26(sp),d3
	subq.w	#1,d3
	move.w	30(sp),d2
	move.w	d2,d0
	neg.w	d0
	andi.w	#3,d0
	add.w	d0,d0
	lea	.copy(pc,d0.w),a2	; enter partway through the first group
	subq.w	#1,d2
	lsr.w	#2,d2
	move.w	34(sp),d1
.row:
	move.w	d2,d0
	jmp	(a2)
.copy:
	rept	4
	move.l	\1,\2
	endr
	dbra	d0,.copy
	adda.w	d1,a0
	adda.w	d1,a1
	dbra	d3,.row
	movem.l	(sp)+,d2-d3/a2
	rts
	endm

_Video_Atari_ScrollFwd:
	COPY_SCROLL_ROWS (a0)+,(a1)+

_Video_Atari_ScrollBack:
	COPY_SCROLL_ROWS -(a0),-(a1)

; Same register ABI as BlitSpriteCode. The viewport has checked capacity.
; Geometry values become instructions, never pointers to temporary plans.
_Video_Atari_QueueSpriteBlit:
	movem.l	d1/a5,-(sp)
	move.l	_g_videoDisplayListNext,a5
	move.w	#$207c,(a5)+
	move.l	a0,(a5)+
	move.w	#$227c,(a5)+
	move.l	a1,(a5)+
	move.w	#$247c,(a5)+
	move.l	a2,(a5)+
	move.w	#$303c,(a5)+
	move.w	d0,(a5)+
	move.w	#$21fc,(a5)+
	move.l	(a3)+,(a5)+
	move.w	#$8a20,(a5)+
	move.w	#$21fc,(a5)+
	move.l	(a3)+,(a5)+
	move.w	#$8a28,(a5)+
	move.w	#$21fc,(a5)+
	move.l	(a3)+,(a5)+
	move.w	#$8a2c,(a5)+
	move.w	#$31fc,(a5)+
	move.w	(a3)+,(a5)+
	move.w	#$8a30,(a5)+
	move.w	#$31fc,(a5)+
	move.w	(a3)+,(a5)+
	move.w	#$8a36,(a5)+
	move.w	#$11fc,(a5)+
	moveq	#0,d1
	move.b	(a3),d1
	move.w	d1,(a5)+
	move.w	#$8a3d,(a5)+
	move.w	#$4239,(a5)+
	move.l	#_g_videoBlitterTileSetup,(a5)+
	move.w	#$4eb9,(a5)+
	move.l	a4,(a5)+
	move.l	a5,_g_videoDisplayListNext
	movem.l	(sp)+,d1/a5
	rts

; Cached geometry and recipe stay alive until their owner's eviction drain.
_Video_Atari_QueueSpriteGeometry:
	move.l	a5,-(sp)
	move.l	_g_videoDisplayListNext,a5
	move.w	#$207c,(a5)+
	move.l	a0,(a5)+
	move.w	#$227c,(a5)+
	move.l	a1,(a5)+
	move.w	#$247c,(a5)+
	move.l	a2,(a5)+
	move.w	#$267c,(a5)+
	move.l	a3,(a5)+
	move.w	#$287c,(a5)+
	move.l	a4,(a5)+
	move.w	#$303c,(a5)+
	move.w	d0,(a5)+
	move.w	#$4e93,(a5)+		; jsr (a3), geometry jumps to the recipe
	move.l	a5,_g_videoDisplayListNext
	move.l	(sp)+,a5
	rts

; Tile launch boundary: d2 pixels, a1 destination. Clobbers d0.
_Video_Atari_QueueTileBlit:
	move.l	#_Video_Atari_BlitTileCode,d0
queue_opaque_tile:
	move.l	a5,-(sp)
	move.l	_g_videoDisplayListNext,a5
	move.w	#$207c,(a5)+
	move.l	d2,(a5)+
	move.w	#$247c,(a5)+
	move.l	a1,(a5)+
	move.w	#$4eb9,(a5)+
	move.l	d0,(a5)+
	move.l	a5,_g_videoDisplayListNext
	move.l	(sp)+,a5
	rts

; C ABI adapter: pixels, destination.
_Video_Atari_QueueTile:
	move.l	d2,-(sp)
	move.l	8(sp),d2
	move.l	12(sp),a1
	jsr	_Video_Atari_QueueTileBlit
	move.l	(sp)+,d2
	rts

; C ABI: cached pixels, destination, mono flag.
_Video_Atari_QueueCpuTile:
	move.l	d2,-(sp)
	move.l	8(sp),d2
	move.l	12(sp),a1
	move.l	#cpu_tile_colour,d0
	tst.w	18(sp)
	beq.s	.emit
	move.l	#cpu_tile_mono,d0
.emit:
	bsr.s	queue_opaque_tile
	move.l	(sp)+,d2
	rts

cpu_tile_colour:
	; 16 packed source rows, one 8-byte group per 160-byte screen line.
	move.l	(a0)+,(a2)
	move.l	(a0)+,4(a2)
tile_offset	set	160
	rept	15
	move.l	(a0)+,tile_offset(a2)
	move.l	(a0)+,tile_offset+4(a2)
tile_offset	set	tile_offset+160
	endr
	rts

cpu_tile_mono:
	; 32 physical scanlines, one longword per 80-byte screen line.
	move.l	(a0)+,(a2)
tile_offset	set	80
	rept	31
	move.l	(a0)+,tile_offset(a2)
tile_offset	set	tile_offset+80
	endr
	rts

; C ABI: cached pixels, 16 mask words, destination. One 24-byte command.
_Video_Atari_QueueMaskedTile:
	move.l	a5,-(sp)
	move.l	_g_videoDisplayListNext,a5
	move.w	#$207c,(a5)+
	move.l	8(sp),(a5)+
	move.w	#$227c,(a5)+
	move.l	12(sp),(a5)+
	move.w	#$247c,(a5)+
	move.l	16(sp),(a5)+
	move.w	#$4eb9,(a5)+
	move.l	#_Video_Atari_MaskedTileCode,(a5)+
	move.l	a5,_g_videoDisplayListNext
	move.l	(sp)+,a5
	rts

; a0 pixels, a1 masks, a2 destination; private playback ABI, d0-d3 scratch.
; Two longword merges per row, preserving pixels outside the 16-bit mask.
_Video_Atari_MaskedTileCode:
	moveq	#15,d3
.row:
	move.w	(a1)+,d0
	move.w	d0,d1
	swap	d0
	move.w	d1,d0
	rept	2
	move.l	(a2),d2
	move.l	(a0)+,d1
	eor.l	d2,d1
	and.l	d0,d1
	eor.l	d1,d2
	move.l	d2,(a2)+
	endr
	lea	152(a2),a2
	dbra	d3,.row
	rts

; C ABI: pixels, packed masks, destination, groups, rows. One 32-byte command.
_Video_Atari_QueueMaskedRect:
	move.l	#_Video_Atari_MaskedRectCode,d0
	bra.s	queue_masked_rect
_Video_Atari_QueueMonoMaskedRect:
	move.l	#mono_masked_rect_code,d0
	bra.s	queue_masked_rect
; Same first five arguments, then source stride in groups and mono flag.
_Video_Atari_QueueCpuSprite:
	move.l	a5,-(sp)
	move.l	_g_videoDisplayListNext,a5
	move.w	#$3e3c,(a5)+	; move.w #stride,d7
	move.w	30(sp),(a5)+
	move.l	a5,_g_videoDisplayListNext
	move.l	(sp)+,a5
	move.l	#masked_rect_strided,d0
	tst.w	30(sp)
	beq.s	queue_masked_rect
	move.l	#mono_masked_rect_strided,d0
queue_masked_rect:
	move.l	a5,-(sp)
	move.l	_g_videoDisplayListNext,a5
	move.w	#$207c,(a5)+
	move.l	8(sp),(a5)+
	move.w	#$227c,(a5)+
	move.l	12(sp),(a5)+
	move.w	#$247c,(a5)+
	move.l	16(sp),(a5)+
	move.w	#$363c,(a5)+
	move.w	22(sp),(a5)+
	move.w	#$383c,(a5)+
	move.w	26(sp),(a5)+
	move.w	#$4eb9,(a5)+
	move.l	d0,(a5)+
	move.l	a5,_g_videoDisplayListNext
	move.l	(sp)+,a5
	rts

; Same ABI as QueueCpuSprite, with a fog mask pointer before mono.
_Video_Atari_QueueCpuFogSprite:
	move.l	a5,-(sp)
	move.l	_g_videoDisplayListNext,a5
	move.w	#$3e3c,(a5)+	; move.w #stride,d7
	move.w	30(sp),(a5)+
	move.w	#$267c,(a5)+	; movea.l #writable,a3
	move.l	32(sp),(a5)+
	move.l	a5,_g_videoDisplayListNext
	move.l	(sp)+,a5
	move.l	#fog_masked_rect_strided,d0
	tst.w	34(sp)
	beq.s	queue_masked_rect
	move.l	#mono_fog_rect_strided,d0
	bra.s	queue_masked_rect

; C ABI: cached code, destination. The routine uses a2 as its only input.
_Video_Atari_QueueCpuBullet:
	move.l	a0,-(sp)
	move.l	_g_videoDisplayListNext,a0
	move.w	#$247c,(a0)+
	move.l	12(sp),(a0)+
	move.w	#$4eb9,(a0)+
	move.l	8(sp),(a0)+
	move.l	a0,_g_videoDisplayListNext
	move.l	(sp)+,a0
	rts

; a0 pixels, a1 masks, a2 destination, d3 groups, d4 rows.
; a6 and d7 hold source padding; 160-byte screen rows, no BLITTER state.
MERGE_CPU_SPRITE_GROUP macro
	move.w	d0,d1
	swap	d0
	move.w	d1,d0
	rept	2
	move.l	(a2),d2
	move.l	(a0)+,d1
	eor.l	d2,d1
	and.l	d0,d1
	eor.l	d1,d2
	move.l	d2,(a2)+
	endr
	endm

_Video_Atari_MaskedRectCode:
	move.w	d3,d7
masked_rect_strided:
	sub.w	d3,d7
	add.w	d7,d7
	movea.w	d7,a6
	lsl.w	#2,d7
	move.w	d3,d6
	lsl.w	#3,d6
	neg.w	d6
	add.w	#160,d6
	subq.w	#1,d3
	subq.w	#1,d4
.row:
	move.w	d3,d5
.group:
	move.w	(a1)+,d0
	beq.s	.empty
	MERGE_CPU_SPRITE_GROUP
	bra.s	.next
.empty:
	addq.l	#8,a0
	addq.l	#8,a2
.next:
	dbra	d5,.group
	adda.w	d7,a0
	adda.l	a6,a1
	adda.w	d6,a2
	dbra	d4,.row
	rts

; a3 points into the viewport's 20-word-per-scanline writable mask.
fog_masked_rect_strided:
	move.w	d3,d0
	add.w	d0,d0
	neg.w	d0
	add.w	#40,d0
	movea.w	d0,a4
	sub.w	d3,d7
	add.w	d7,d7
	movea.w	d7,a6
	lsl.w	#2,d7
	move.w	d3,d6
	lsl.w	#3,d6
	neg.w	d6
	add.w	#160,d6
	subq.w	#1,d3
	subq.w	#1,d4
.row:
	move.w	d3,d5
.group:
	move.w	(a1)+,d0
	and.w	(a3)+,d0
	beq.s	.empty
	MERGE_CPU_SPRITE_GROUP
	bra.s	.next
.empty:
	addq.l	#8,a0
	addq.l	#8,a2
.next:
	dbra	d5,.group
	adda.w	d7,a0
	adda.l	a6,a1
	adda.w	d6,a2
	adda.l	a4,a3
	dbra	d4,.row
	rts

; A logical group spans one longword on each physical row.
MONO_SPRITE_ROWS macro
	ifne	\1
	movea.l	a3,a6
	else
	move.w	d7,d0
	sub.w	d3,d0
	add.w	d0,d0
	movea.w	d0,a6
	endc
	lsl.w	#2,d7
	move.w	d3,d6
	lsl.w	#2,d6
	neg.w	d6
	add.w	#80,d6
	lea	mono_opacity(pc),a5
	subq.w	#1,d3
	subq.w	#1,d4
.row:
	lea	(a0,d7.w),a3
	lea	80(a2),a4
	move.w	d3,d5
.group:
	move.w	(a1)+,d0
	ifne	\1
	and.w	(a6)+,d0
	endc
	beq.s	.empty
	ifne	\1
	cmpi.w	#$ffff,d0
	beq.s	.opaque
	endc
	moveq	#0,d1
	move.b	d0,d1
	add.w	d1,d1
	lsr.w	#8,d0
	add.w	d0,d0
	move.w	(a5,d0.w),d0
	swap	d0
	move.w	(a5,d1.w),d0
	move.l	(a2),d2
	move.l	(a0)+,d1
	eor.l	d2,d1
	and.l	d0,d1
	eor.l	d1,d2
	move.l	d2,(a2)+
	move.l	(a4),d2
	move.l	(a3)+,d1
	eor.l	d2,d1
	and.l	d0,d1
	eor.l	d1,d2
	move.l	d2,(a4)+
	bra.s	.next
	ifne	\1
.opaque:
	move.l	(a0)+,(a2)+
	move.l	(a3)+,(a4)+
	bra.s	.next
	endc
.empty:
	addq.l	#4,a0
	addq.l	#4,a3
	addq.l	#4,a2
	addq.l	#4,a4
.next:
	dbra	d5,.group
	ifne	\1
	; d3 is groups - 1, d7 is the physical source row size in bytes.
	moveq	#38,d1
	sub.w	d3,d1
	sub.w	d3,d1
	adda.w	d1,a6
	move.w	d7,d1
	lsr.w	#1,d1
	sub.w	d3,d1
	sub.w	d3,d1
	subq.w	#2,d1
	else
	move.w	a6,d1
	endc
	adda.w	d1,a1
	add.w	d1,d1
	lea	(a3,d1.w),a0
	lea	(a4,d6.w),a2
	dbra	d4,.row
	rts
	endm

mono_masked_rect_code:
	move.w	d3,d7
mono_masked_rect_strided:
	MONO_SPRITE_ROWS 0

mono_fog_rect_strided:
	MONO_SPRITE_ROWS 1

mono_opacity:
mask_byte	set	0
	rept	256
mask_bits	set	(mask_byte|(mask_byte<<4))&$0f0f
mask_bits	set	(mask_bits|(mask_bits<<2))&$3333
mask_bits	set	(mask_bits|(mask_bits<<1))&$5555
	dc.w	mask_bits|(mask_bits<<1)
mask_byte	set	mask_byte+1
	endr

; a0 pixels, a2 destination. Retain the existing opaque-tile setup cache.
_Video_Atari_BlitTileCode:
	tst.b	_g_videoBlitterTileSetup
	bne.s	tile_ready
.idle:
	tst.b	$ffff8a3c.w
	bmi.s	.idle
	move.l	#$00020002,$ffff8a20.w
	move.l	#$ffffffff,$ffff8a28.w
	move.l	#$ffff0002,$ffff8a2c.w
tile_yinc:
	move.w	#154,$ffff8a30.w
tile_words:
	move.w	#4,$ffff8a36.w
	move.w	#$0203,$ffff8a3a.w
	move.b	#0,$ffff8a3d.w
	move.b	#1,_g_videoBlitterTileSetup
tile_ready:
	move.l	a0,$ffff8a24.w
tile_destination:
	move.l	a2,$ffff8a32.w
tile_rows:
	move.w	#16,$ffff8a38.w
	move.b	#$c0,$ffff8a3c.w
.wait:
	tst.b	$ffff8a3c.w
	bmi.s	.wait
	rts

; a0 source, a2 destination, d0 rows, d1 HOP/OP, d2 start/halftone line.
_Video_Atari_BlitPlaneCode:
	move.w	d1,$ffff8a3a.w
	move.l	a0,$ffff8a24.w
plane_destination:
	move.l	a2,$ffff8a32.w
	move.w	d0,$ffff8a38.w
	move.b	d2,$ffff8a3c.w
.wait:
	btst	#7,$ffff8a3c.w
	bne.s	.wait
	rts

; No arguments: frame-stable destination/pattern/OP pointers at 0/4/8.
; Fixed four-plane geometry; only caller-saved d0-d1/a0-a1 are clobbered.
_Video_Atari_TileCursorTail:
.idle:
	tst.b	$ffff8a3c.w
	bmi.s	.idle
	clr.b	_g_videoBlitterTileSetup
	move.l	_g_videoTileCursorBlit+4,a0
	cmpa.l	_g_videoBlitterHalftonePattern,a0
	beq.s	.pattern_ready
	move.l	a0,_g_videoBlitterHalftonePattern
	movem.l	(a0)+,d0-d1
	movem.l	d0-d1,$ffff8a00.w
	movem.l	(a0)+,d0-d1
	movem.l	d0-d1,$ffff8a08.w
	movem.l	(a0)+,d0-d1
	movem.l	d0-d1,$ffff8a10.w
	movem.l	(a0)+,d0-d1
	movem.l	d0-d1,$ffff8a18.w
.pattern_ready:
	move.l	_g_videoTileCursorBlit+8,a1
	move.l	_g_videoTileCursorBlit,a0
	move.l	#$ffffffff,$ffff8a28.w
	move.l	#$ffff0008,$ffff8a2c.w
	move.w	#160,$ffff8a30.w
	move.w	#1,$ffff8a36.w
	move.b	#1,$ffff8a3a.w
	clr.b	$ffff8a3d.w
	move.b	(a1)+,$ffff8a3b.w
cursor_destination0:
	move.l	a0,$ffff8a32.w
	addq.l	#2,a0
	move.w	#16,$ffff8a38.w
	move.b	#$c0,$ffff8a3c.w
	nop
	move.b	(a1)+,$ffff8a3b.w
cursor_destination1:
	move.l	a0,$ffff8a32.w
	addq.l	#2,a0
	move.w	#16,$ffff8a38.w
	move.b	#$c0,$ffff8a3c.w
	nop
	move.b	(a1)+,$ffff8a3b.w
cursor_destination2:
	move.l	a0,$ffff8a32.w
	addq.l	#2,a0
	move.w	#16,$ffff8a38.w
	move.b	#$c0,$ffff8a3c.w
	nop
	move.b	(a1)+,$ffff8a3b.w
cursor_destination3:
	move.l	a0,$ffff8a32.w
	move.w	#16,$ffff8a38.w
	move.b	#$c0,$ffff8a3c.w
.wait:
	tst.b	$ffff8a3c.w
	bmi.s	.wait
	move.b	#2,$ffff8a3a.w
	move.b	#1,_g_videoTileCursorRestored
	rts

; Initialization only, with no queued draws. Select once, not at each launch.
; MOVE.L An,abs.w and MOVE.W An,abs.w have the same instruction length.
_Video_Atari_ConfigureBlitterDestination:
	move.w	#154,tile_yinc+2
	move.w	#4,tile_words+2
	move.w	#16,tile_rows+2
	tst.l	8(sp)
	beq.s	.colour
	move.w	#78,tile_yinc+2
	move.w	#2,tile_words+2
	move.w	#32,tile_rows+2
.colour:
	move.l	4(sp),d0
	lea	destination_writes(pc),a0
	moveq	#5,d1
.next:
	move.l	(a0)+,a1
	andi.w	#$efff,(a1)
	move.w	#$8a32,2(a1)
	tst.l	d0
	beq.s	.full
	ori.w	#$1000,(a1)
	move.w	#$8a34,2(a1)
.full:
	dbra	d1,.next
	rts
destination_writes:
	dc.l	tile_destination,plane_destination
	dc.l	cursor_destination0,cursor_destination1,cursor_destination2,cursor_destination3
