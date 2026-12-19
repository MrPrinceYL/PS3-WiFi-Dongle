/* Entry and syscall stub of the eurus_sniffer payload (position independent). */
	.section .text.start,"ax"
	.globl _start
_start:
	mflr	0
	std	0,16(1)
	stdu	1,-128(1)
	std	2,40(1)
	bl	1f
1:	mflr	3
	addi	3,3,_start-1b		/* r3 = payload base */
	addi	4,3,sc726_stub-_start	/* r4 = absolute stub address */
	bl	payload_install
	nop
	ld	2,40(1)
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	blr

/* Syscall table entry 726 points to a descriptor {sc726_stub, kernel TOC}.
 * Args r3..r5 untouched; r6 = payload base; tail-call into C. */
	.globl sc726_stub
sc726_stub:
	mflr	0
	bl	2f
2:	mflr	6
	mtlr	0
	addi	6,6,_start-2b
	b	sniff726_c
