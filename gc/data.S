	.macro rom name, file
	.section .rodata.\name, "a"
	.balign 32
	.global rom_\name
rom_\name:
	.incbin "\file"   /* map via -Wa,-I (Makefile: DATADIR) */
	.endm
	rom prog, prog.bin
	rom boot, boot.bin
	rom bank, bank.bin
	rom tgpprog, tgpprog.bin
	rom tgptab, tgptab.bin
	rom tgpdata, tgpdata.bin
	rom eeprom, eeprom.bin
#ifdef PACK
	rom progx, progx.bin
#endif
	/* alleen de geraakte modelpagina's: ./host/vrhost data 3600 --race --pages data/polysub.bin */
	rom polysub, polysub.bin
