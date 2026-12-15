	xdef	_set_dma_sound	; export symbols
	xdef	_set_dma_sound_supervisor
	xdef	_stop_dma_sound
	xdef	_get_dma_status

	; 3 arguments on stack: void * buffer, long len, long mode
_set_dma_sound:
	movem.l	d5-d7,-(sp)
	move.l	24(sp),d7	; mode
	move.l	20(sp),d6	; len
	move.l	16(sp),d5	; buffer
	add.l	d5,d6	; d6 = buffer end

	pea		setdma(pc)
	move	#38,-(sp)	; Supexec
	trap	#14			; XBIOS
	addq.l	#6,sp

	movem.l	(sp)+,d5-d7
	rts

	; Same ABI, but caller is already supervisor: no XBIOS trampoline.
_set_dma_sound_supervisor:
	movem.l	d5-d7,-(sp)
	move.l	24(sp),d7
	move.l	20(sp),d6
	move.l	16(sp),d5
	add.l	d5,d6
	bsr	setdma
	movem.l	(sp)+,d5-d7
	rts

_stop_dma_sound:
	clr.b    $FFFF8901.w;DMA OFF
	rts

_get_dma_status:
	move.b	$FFFF8901.w,d0
	rts

setdmaaddrsub:	; set start/end address
	swap	d1
	move.b	d1,1(a0)	; hi byte
	swap	d1
	move.b	d1,5(a0)	; low byte; leave callee-saved d2 intact
	lsr.w	#8,d1
	move.b	d1,3(a0)	; mid byte
	rts

setdma:
	clr.b    $FFFF8901.w;DMA OFF
	; SET DMA playback
	move.l   d5,d1
	lea		$FFFF8902.w,a0	; start address
	bsr.s	setdmaaddrsub

	move.l   d6,d1
	lea		12(a0),a0	;$FFFF890E.w,a0	; end address
	bsr.s	setdmaaddrsub

	;   6258HZ (d0=0) not available on Falcon
	;  12517HZ (d0=1)
	;  25033HZ (d0=2)
	;  50066HZ (d0=3)
	move.l	d7,d0	; mode, passed in from set_dma_sound's 3rd argument
	ori.b	#$80,d0		; set Mono Flag
	move.b	d0,$FFFF8921.w

	move.b  #1,$FFFF8901.w     * Start playback, single pass mode - stops at end
	;move.b  #3,$FFFF8901.w     * Start playback, loop mode  - stops not self. Stop by resetting bit 0 .
	rts
