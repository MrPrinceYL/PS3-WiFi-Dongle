/* Entry and callback stubs of the rt5370 probe payload (position independent).
 * Each stub puts the payload base into the first free argument register and
 * tail-calls its C handler, so the caller's lr is kept. */
	.section .text.start,"ax"
	.globl _start
_start:
	mflr	0
	std	0,16(1)
	stdu	1,-128(1)
	std	2,40(1)
	bl	1f
1:	mflr	3
	addi	3,3,_start-1b		/* r3 = base */
	addi	4,3,probe_stub-_start
	addi	5,3,attach_stub-_start
	addi	6,3,detach_stub-_start
	addi	7,3,cb_stub-_start
	bl	payload_entry
	nop
	ld	2,40(1)
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	blr

.macro STUB name, reg, target
	.globl \name
\name:
	mflr	0
	bl	2f
2:	mflr	\reg
	mtlr	0
	addi	\reg,\reg,_start-2b
	b	\target
.endm

	STUB probe_stub, 5, rt_probe	/* probe(dev_id, out) */
	STUB attach_stub, 4, rt_attach	/* attach(dev_id) */
	STUB detach_stub, 4, rt_detach	/* detach(dev_id) */
	STUB cb_stub, 6, rt_xfer_done	/* done(result, count, arg) */
