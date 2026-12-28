/* SPDX-License-Identifier: GPL-2.0-only */
/* Mainline board DTB for the Motorola Edge 30 Pro, see hiphi_boot.c */
	.section .rodata, "a"
	.balign	8
	.globl	hiphi_dtb
hiphi_dtb:
	.incbin	"arch/arm64/boot/dts/qcom/sm8450-motorola-hiphi.dtb"
	.globl	hiphi_dtb_end
hiphi_dtb_end:
