/* Entry and callback stubs of the rt5370 development driver (position independent). */
	.section .text.start,"ax"
	.globl _start
_start:
	mflr	0
	std	0,16(1)
	stdu	1,-128(1)
	std	2,40(1)
	bl	1f
1:	mflr	3
	addi	3,3,_start-1b		/* r3 = base, r4 = address of the stub table */
	addi	4,3,stub_table-_start
	bl	payload_entry
	nop
	ld	2,40(1)
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	blr

.macro STUB name, reg, target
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
	STUB thread_stub, 4, rt_thread	/* thread(arg) */
	STUB sys_stub, 6, rt_syscall	/* syscall(op, a, b) */
	STUB off_stub, 6, rt_shutdown	/* sys_sm_shutdown(a, b, c) */

	.balign 8
stub_table:	/* offsets from _start, read by payload_entry */
	.quad probe_stub-_start, attach_stub-_start, detach_stub-_start, cb_stub-_start, thread_stub-_start
	.quad sys_stub-_start, off_stub-_start
