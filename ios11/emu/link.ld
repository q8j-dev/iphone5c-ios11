ENTRY(_start)
PHDRS
{
  text PT_LOAD FLAGS(5);
  data PT_LOAD FLAGS(6);
}
SECTIONS
{
  . = 0x4000;
  .text : { *(.text.start) *(.text .text.*) *(.rodata .rodata.*) } :text
  .ARM.exidx : { __exidx_start = .; *(.ARM.exidx*) __exidx_end = .; }
  .rel.dyn : { __rel_start = .; *(.rel.dyn) __rel_end = .; }
  . = ALIGN(0x4000);
  .data : { *(.data.rel.ro*) *(.got*) *(.data .data.*) } :data
  .bss : { *(.bss .bss.* COMMON) }
  /DISCARD/ : { *(.dynamic) *(.dynsym) *(.dynstr) *(.hash) *(.gnu.hash) *(.interp) *(.ARM.attributes) *(.comment) }
}
