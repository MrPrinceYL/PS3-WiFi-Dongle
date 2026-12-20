/* RTL8192CU firmware built into rtlmod.bin (linux-firmware rtlwifi/rtl8192cufw_*.bin,
 * kept locally in fw/realtek, not in the repository). Paths relative to src/rt5370/mod.
 * Only TMSC and B: the module must stay below its size limit, and firmware A is only
 * for the early UMC A-cut RTL8188CU/RTL8191CU (hw_probe refuses those). */
	.section .rodata
	.balign 8
	.globl rtl_fw_tmsc, rtl_fw_tmsc_end, rtl_fw_b, rtl_fw_b_end
rtl_fw_tmsc:
	.incbin "../../../fw/realtek/rtl8192cufw_TMSC.bin"
rtl_fw_tmsc_end:
	.balign 8
rtl_fw_b:
	.incbin "../../../fw/realtek/rtl8192cufw_B.bin"
rtl_fw_b_end:
	.balign 8
