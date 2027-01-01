; Rows of pixels for 32 bit screens, written for flat assembler (FASM).
;
; This file is part of libnsfb, http://www.netsurf-browser.org/
; Licenced under the MIT License,
;                http://www.opensource.org/licenses/mit-license.php
;
; Images hold red, green, blue, alpha. The screen holds blue, green, red and
; an unused byte. The processor needs SSE2.
; All functions follow the C convention and give the pixels of the C code:
; (new * alpha + old * (256 - alpha)) / 256, and an alpha of 255 is opaque.

format ELF

section '.text' executable align 16

public nsfb_row_copy
public nsfb_row_blend
public nsfb_row_text
public nsfb_row_cross
public nsfb_row_add
public nsfb_row_alpha
public nsfb_row_fill
public nsfb_row_read

; Set the constants. xmm7 = 0, xmm6 = 256 in words, xmm5 = 255 in words.
macro constants
{
	pxor	xmm7, xmm7
	pcmpeqw xmm6, xmm6
	movdqa	xmm5, xmm6
	psrlw	xmm6, 15
	psllw	xmm6, 8
	psrlw	xmm5, 8
}

; Mix two pixels. new and old are pixels as words, alpha has the alpha of
; each pixel in its four words. The result is in new. xmm4 is lost.
macro mix new, old, alpha
{
	movdqa	xmm4, alpha
	pcmpeqw xmm4, xmm5
	psubw	alpha, xmm4
	movdqa	xmm4, xmm6
	psubw	xmm4, alpha
	pmullw	new, alpha
	pmullw	old, xmm4
	paddw	new, old
	psrlw	new, 8
}

; void nsfb_row_copy(uint32_t *screen, const uint32_t *image, int count)
; Copy opaque pixels.
align 16
nsfb_row_copy:
	push	esi edi
	mov	edi, [esp + 12]
	mov	esi, [esp + 16]
	mov	ecx, [esp + 20]
	pcmpeqw xmm5, xmm5
	psrlw	xmm5, 8
	sub	ecx, 4
	jl	.rest
align 16
.four:
	movdqu	xmm0, [esi]
	movdqa	xmm1, xmm5
	pandn	xmm1, xmm0
	pand	xmm0, xmm5
	pshuflw xmm0, xmm0, 10110001b
	pshufhw xmm0, xmm0, 10110001b
	por	xmm0, xmm1
	movdqu	[edi], xmm0
	add	esi, 16
	add	edi, 16
	sub	ecx, 4
	jge	.four
.rest:
	add	ecx, 4
	jz	.done
.one:
	mov	eax, [esi]
	bswap	eax
	shr	eax, 8
	mov	[edi], eax
	add	esi, 4
	add	edi, 4
	dec	ecx
	jnz	.one
.done:
	pop	edi esi
	ret

; void nsfb_row_blend(uint32_t *screen, const uint32_t *image, int count)
; Put pixels with alpha on the screen.
align 16
nsfb_row_blend:
	push	esi edi ebx
	mov	edi, [esp + 16]
	mov	esi, [esp + 20]
	mov	ecx, [esp + 24]
	constants
	sub	ecx, 2
	jl	.rest
align 16
.two:
	mov	eax, [esi]
	mov	edx, [esi + 4]
	mov	ebx, eax
	or	eax, edx
	and	ebx, edx
	shr	eax, 24
	jz	.next
	cmp	ebx, 0xff000000
	jae	.opaque
	movq	xmm0, [esi]
	movq	xmm1, [edi]
	punpcklbw xmm0, xmm7
	punpcklbw xmm1, xmm7
	pshuflw xmm2, xmm0, 11111111b
	pshufhw xmm2, xmm2, 11111111b
	pshuflw xmm0, xmm0, 11000110b
	pshufhw xmm0, xmm0, 11000110b
	mix	xmm0, xmm1, xmm2
	packuswb xmm0, xmm0
	movq	[edi], xmm0
.next:
	add	esi, 8
	add	edi, 8
	sub	ecx, 2
	jge	.two
	jmp	.rest
.opaque:
	mov	eax, [esi]
	bswap	eax
	bswap	edx
	shr	eax, 8
	shr	edx, 8
	mov	[edi], eax
	mov	[edi + 4], edx
	jmp	.next
.rest:
	add	ecx, 2
	jz	.done
	test	dword [esi], 0xff000000
	jz	.done
	movd	xmm0, [esi]
	movd	xmm1, [edi]
	punpcklbw xmm0, xmm7
	punpcklbw xmm1, xmm7
	pshuflw xmm2, xmm0, 11111111b
	pshuflw xmm0, xmm0, 11000110b
	mix	xmm0, xmm1, xmm2
	packuswb xmm0, xmm0
	movd	[edi], xmm0
.done:
	pop	ebx edi esi
	ret

; void nsfb_row_text(uint32_t *screen, const uint8_t *cover, int count,
;		uint32_t pixel)
; Put one row of a letter on the screen. cover has one byte per pixel, pixel
; is the colour in the form of the screen.
align 16
nsfb_row_text:
	push	esi edi
	mov	edi, [esp + 12]
	mov	esi, [esp + 16]
	mov	ecx, [esp + 20]
	mov	edx, [esp + 24]
	constants
	movd	xmm3, edx
	punpcklbw xmm3, xmm7
	punpcklqdq xmm3, xmm3
	sub	ecx, 2
	jl	.rest
align 16
.two:
	movzx	eax, word [esi]
	test	eax, eax
	jz	.next
	cmp	eax, 0xffff
	je	.full
	movd	xmm2, eax
	punpcklbw xmm2, xmm7
	punpcklwd xmm2, xmm2
	punpckldq xmm2, xmm2
	movq	xmm1, [edi]
	punpcklbw xmm1, xmm7
	movdqa	xmm0, xmm3
	mix	xmm0, xmm1, xmm2
	packuswb xmm0, xmm0
	movq	[edi], xmm0
.next:
	add	esi, 2
	add	edi, 8
	sub	ecx, 2
	jge	.two
	jmp	.rest
.full:
	mov	[edi], edx
	mov	[edi + 4], edx
	jmp	.next
.rest:
	add	ecx, 2
	jz	.done
	movzx	eax, byte [esi]
	test	eax, eax
	jz	.done
	movd	xmm2, eax
	pshuflw xmm2, xmm2, 0
	movd	xmm1, [edi]
	punpcklbw xmm1, xmm7
	movdqa	xmm0, xmm3
	mix	xmm0, xmm1, xmm2
	packuswb xmm0, xmm0
	movd	[edi], xmm0
.done:
	pop	edi esi
	ret

; void nsfb_row_cross(const struct nsfb_edge *edge,
;		const uint32_t *active, int count, float y, float left,
;		struct nsfb_cross *out)
; Find where lines cross the four thin rows of a row of pixels. The place in a
; row that is not crossed is where the line would be if it was longer.
align 16
nsfb_row_cross:
	push	esi edi ebx
	mov	esi, [esp + 16]
	mov	edx, [esp + 20]
	mov	ecx, [esp + 24]
	movss	xmm6, [esp + 28]
	movss	xmm7, [esp + 32]
	mov	edi, [esp + 36]
	shufps	xmm6, xmm6, 0
	shufps	xmm7, xmm7, 0
	addps	xmm6, dqword [thin_rows]
	test	ecx, ecx
	jle	.done
align 16
.line:
	mov	eax, [edx]
	lea	eax, [eax + eax * 4]
	lea	eax, [esi + eax * 4]
	movups	xmm0, [eax]
	movaps	xmm1, xmm0
	movaps	xmm2, xmm0
	shufps	xmm1, xmm1, 01010101b
	shufps	xmm2, xmm2, 11111111b
	movaps	xmm3, xmm6
	movaps	xmm4, xmm1
	cmpltps xmm3, xmm2
	cmpleps xmm4, xmm6
	andps	xmm3, xmm4
	movmskps ebx, xmm3
	movaps	xmm5, xmm0
	shufps	xmm0, xmm0, 10101010b
	shufps	xmm5, xmm5, 0
	movaps	xmm4, xmm6
	subps	xmm0, xmm5
	subps	xmm4, xmm1
	subps	xmm2, xmm1
	mulps	xmm0, xmm4
	divps	xmm0, xmm2
	addps	xmm0, xmm5
	subps	xmm0, xmm7
	mov	eax, [eax + 16]
	movups	[edi], xmm0
	mov	[edi + 16], ebx
	mov	[edi + 20], eax
	add	edi, 24
	add	edx, 4
	dec	ecx
	jnz	.line
.done:
	pop	ebx edi esi
	ret

; void nsfb_row_add(float *cover, int count)
; Add one to the cover of pixels.
align 16
nsfb_row_add:
	mov	eax, [esp + 4]
	mov	ecx, [esp + 8]
	movaps	xmm1, dqword [ones]
	sub	ecx, 4
	jl	.rest
align 16
.four:
	movups	xmm0, [eax]
	addps	xmm0, xmm1
	movups	[eax], xmm0
	add	eax, 16
	sub	ecx, 4
	jge	.four
.rest:
	add	ecx, 4
	jz	.done
.one:
	movss	xmm0, [eax]
	addss	xmm0, xmm1
	movss	[eax], xmm0
	add	eax, 4
	dec	ecx
	jnz	.one
.done:
	ret

; void nsfb_row_alpha(uint32_t *row, const float *cover, int count,
;		uint32_t colour, int alpha)
; Make pixels of one colour. A cover of four or more gives the full alpha.
align 16
nsfb_row_alpha:
	push	esi edi
	mov	edi, [esp + 12]
	mov	esi, [esp + 16]
	mov	ecx, [esp + 20]
	movd	xmm5, [esp + 24]
	cvtsi2ss xmm4, dword [esp + 28]
	pshufd	xmm5, xmm5, 0
	shufps	xmm4, xmm4, 0
	movaps	xmm3, dqword [quarters]
	movaps	xmm2, dqword [ones]
	movaps	xmm1, dqword [halves]
	sub	ecx, 4
	jl	.rest
align 16
.four:
	movups	xmm0, [esi]
	mulps	xmm0, xmm3
	minps	xmm0, xmm2
	mulps	xmm0, xmm4
	addps	xmm0, xmm1
	cvttps2dq xmm0, xmm0
	pslld	xmm0, 24
	por	xmm0, xmm5
	movdqu	[edi], xmm0
	add	esi, 16
	add	edi, 16
	sub	ecx, 4
	jge	.four
.rest:
	add	ecx, 4
	jz	.done
.one:
	movss	xmm0, [esi]
	mulss	xmm0, xmm3
	minss	xmm0, xmm2
	mulss	xmm0, xmm4
	addss	xmm0, xmm1
	cvttps2dq xmm0, xmm0
	pslld	xmm0, 24
	por	xmm0, xmm5
	movd	[edi], xmm0
	add	esi, 4
	add	edi, 4
	dec	ecx
	jnz	.one
.done:
	pop	edi esi
	ret

; void nsfb_row_fill(uint32_t *screen, uint32_t pixel, int count)
; Set pixels to one value.
align 16
nsfb_row_fill:
	push	edi
	mov	edi, [esp + 8]
	mov	eax, [esp + 12]
	mov	ecx, [esp + 16]
	cmp	ecx, 8
	jl	.rest
	movd	xmm0, eax
	pshufd	xmm0, xmm0, 0
.align:
	test	edi, 15
	jz	.aligned
	mov	[edi], eax
	add	edi, 4
	dec	ecx
	jmp	.align
.aligned:
	sub	ecx, 8
	jl	.end
align 16
.eight:
	movdqa	[edi], xmm0
	movdqa	[edi + 16], xmm0
	add	edi, 32
	sub	ecx, 8
	jge	.eight
.end:
	add	ecx, 8
.rest:
	test	ecx, ecx
	jle	.done
.one:
	mov	[edi], eax
	add	edi, 4
	dec	ecx
	jnz	.one
.done:
	pop	edi
	ret

; void nsfb_row_read(uint32_t *image, const uint32_t *screen, int count)
; Get pixels of the screen as colours, with 0 in the byte for alpha.
align 16
nsfb_row_read:
	push	esi edi
	mov	edi, [esp + 12]
	mov	esi, [esp + 16]
	mov	ecx, [esp + 20]
	pcmpeqw xmm5, xmm5
	psrlw	xmm5, 8
	movdqa	xmm4, xmm5
	pslld	xmm4, 16
	psrld	xmm4, 16
	pslld	xmm4, 8
	sub	ecx, 4
	jl	.rest
align 16
.four:
	movdqu	xmm0, [esi]
	movdqa	xmm1, xmm0
	pand	xmm0, xmm5
	pand	xmm1, xmm4
	pshuflw xmm0, xmm0, 10110001b
	pshufhw xmm0, xmm0, 10110001b
	por	xmm0, xmm1
	movdqu	[edi], xmm0
	add	esi, 16
	add	edi, 16
	sub	ecx, 4
	jge	.four
.rest:
	add	ecx, 4
	jz	.done
.one:
	mov	eax, [esi]
	bswap	eax
	shr	eax, 8
	mov	[edi], eax
	add	esi, 4
	add	edi, 4
	dec	ecx
	jnz	.one
.done:
	pop	edi esi
	ret

section '.rodata' align 16

thin_rows dd 0.125, 0.375, 0.625, 0.875
quarters  dd 0.25, 0.25, 0.25, 0.25
halves	  dd 0.5, 0.5, 0.5, 0.5
ones	  dd 1.0, 1.0, 1.0, 1.0

section '.note.GNU-stack'
