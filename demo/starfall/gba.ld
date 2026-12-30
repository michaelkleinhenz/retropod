MEMORY { rom : ORIGIN = 0x08000000, LENGTH = 1M  iwram : ORIGIN = 0x03000000, LENGTH = 28K }
SECTIONS {
	.text : { KEEP(*(.start)) *(.text*) *(.rodata*) . = ALIGN(4); } > rom
	.data : { __data_start = .; *(.data*) *(.iwram*) . = ALIGN(4); __data_end = .; } > iwram AT > rom
	__data_lma = LOADADDR(.data);
	.bss : { __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end = .; } > iwram
}
