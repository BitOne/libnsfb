; Copy to the screen of KolibriOS, written for flat assembler (FASM).
;
; This file is part of libnsfb, http://www.netsurf-browser.org/
; Licenced under the MIT License,
;                http://www.opensource.org/licenses/mit-license.php
;
; The processor needs SSE2. The function follows the C convention.

format ELF

section '.text' executable align 16

public nsfb_screen_rows

; void nsfb_screen_rows(uint32_t at, const void *from, int width, int height,
;		int screen_pitch, int from_pitch)
; Copy rows of pixels to the screen of KolibriOS, whose memory is behind gs.
; The writes go past the caches.
align 16
nsfb_screen_rows:
	push	ebp ebx esi edi
.row:
	mov	edi, [esp + 20]
	mov	esi, [esp + 24]
	mov	ecx, [esp + 28]
.start:
	test	edi, 15
	jz	.aligned
	mov	eax, [esi]
	mov	[gs:edi], eax
	add	esi, 4
	add	edi, 4
	dec	ecx
	jnz	.start
.aligned:
	sub	ecx, 16
	jl	.few
align 16
.many:
	prefetchnta [esi + 256]
	movdqu	xmm0, [esi]
	movdqu	xmm1, [esi + 16]
	movdqu	xmm2, [esi + 32]
	movdqu	xmm3, [esi + 48]
	movntdq	[gs:edi], xmm0
	movntdq	[gs:edi + 16], xmm1
	movntdq	[gs:edi + 32], xmm2
	movntdq	[gs:edi + 48], xmm3
	add	esi, 64
	add	edi, 64
	sub	ecx, 16
	jge	.many
.few:
	add	ecx, 16
	jz	.next
.one:
	mov	eax, [esi]
	mov	[gs:edi], eax
	add	esi, 4
	add	edi, 4
	dec	ecx
	jnz	.one
.next:
	mov	eax, [esp + 36]
	add	[esp + 20], eax
	mov	eax, [esp + 40]
	add	[esp + 24], eax
	dec	dword [esp + 32]
	jnz	.row
	sfence
	pop	edi esi ebx ebp
	ret

section '.note.GNU-stack'
