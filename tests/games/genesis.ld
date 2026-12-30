SECTIONS { . = 0; .text : { *(.start) *(.text*) *(.rodata*) *(.data*) } /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) } }
