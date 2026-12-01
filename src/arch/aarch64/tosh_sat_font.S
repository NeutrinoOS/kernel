.section .rodata
.global kernel_tosh_sat_f14
.type kernel_tosh_sat_f14, %object
kernel_tosh_sat_f14:
    .incbin "shared/include/TOSH-SAT.F14"
.size kernel_tosh_sat_f14, . - kernel_tosh_sat_f14
