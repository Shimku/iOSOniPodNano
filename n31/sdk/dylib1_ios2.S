/* Minimal Apple Csu dylib1.o equivalent for ARMv6 iPhone OS 2.x (classic dyld ABI). */
    .section __DATA,__dyld
    .align 2
L_dyld_lazy_binder:
    .long 0x2fe01000
L_dyld_func_lookup:
    .long 0x2fe01008

    .section __DATA,__data
    .align 2
L_mhdr_ptr:
    .long ___dso_handle

    .section __TEXT,__text
    .align 2
    .private_extern dyld_stub_binding_helper
dyld_stub_binding_helper:
    str r12, [sp, #-4]!
    ldr r12, L_off_mhdr
L_pic_mhdr:
    ldr r12, [pc, r12]
    str r12, [sp, #-4]!
    ldr r12, L_off_binder
L_pic_binder:
    ldr pc, [pc, r12]
L_off_mhdr:
    .long L_mhdr_ptr - (L_pic_mhdr + 8)
L_off_binder:
    .long L_dyld_lazy_binder - (L_pic_binder + 8)
