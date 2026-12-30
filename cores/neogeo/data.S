/* GnGeo's list of games and tables of two protection chips */
	.section .rodata
	.global neo_drivers, neo_drivers_end, neo_cmc42, neo_cmc50, neo_data_end
	.hidden neo_drivers, neo_drivers_end, neo_cmc42, neo_cmc50, neo_data_end
neo_drivers: .incbin "drivers.bin"
neo_drivers_end:
	.balign 4
neo_cmc42: .incbin "rom/cmc42.xor"
neo_cmc50: .incbin "rom/cmc50.xor"
neo_data_end:
