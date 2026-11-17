#include <riscv.h>

    .macro SAVE_ALL
    .align 2

    csrw sscratch, sp

    addi sp, sp, -36 * REGBYTES
    # save gprs
    STORE  x1,1*REGBYTES(sp)
    STORE  x3,3*REGBYTES(sp)
    STORE  x4,4*REGBYTES(sp)
    STORE  x5,5*REGBYTES(sp)
    STORE  x6,6*REGBYTES(sp)
    STORE  x7,7*REGBYTES(sp)
    STORE  x8,8*REGBYTES(sp)
    STORE  x9,9*REGBYTES(sp)
    STORE  x10,10*REGBYTES(sp)
    STORE  x11,11*REGBYTES(sp)
    STORE  x12,12*REGBYTES(sp)
    STORE  x13,13*REGBYTES(sp)
    STORE  x14,14*REGBYTES(sp)
    STORE  x15,15*REGBYTES(sp)
    STORE  x16,16*REGBYTES(sp)
    STORE  x17,17*REGBYTES(sp)
    STORE  x18,18*REGBYTES(sp)
    STORE  x19,19*REGBYTES(sp)
    STORE  x20,20*REGBYTES(sp)
    STORE  x21,21*REGBYTES(sp)
    STORE  x22,22*REGBYTES(sp)
    STORE  x23,23*REGBYTES(sp)
    STORE  x24,24*REGBYTES(sp)
    STORE  x25,25*REGBYTES(sp)
    STORE  x26,26*REGBYTES(sp)
    STORE  x27,27*REGBYTES(sp)
    STORE  x28,28*REGBYTES(sp)
    STORE  x29,29*REGBYTES(sp)
    STORE  x30,30*REGBYTES(sp)
    STORE  x31,31*REGBYTES(sp)

    # get sr, epc, badvaddr, cause
    csrr s0, sscratch
    csrr s1, sstatus
    csrr s2, sepc
    csrr s3, 0x143
    csrr s4, scause

    STORE s0, 2*REGBYTES(sp)
    STORE s1, 32*REGBYTES(sp)
    STORE s2, 33*REGBYTES(sp)
    STORE s3, 34*REGBYTES(sp)
    STORE s4, 35*REGBYTES(sp)
    .endm

    .macro RESTORE_ALL

    #lab3 function1 2413740
    # ==================================================================
    # RESTORE_ALL：SAVE_ALL 的严格逆操作，从栈顶 trapframe 恢复处理器状态。
    # 进入本宏时的约定：sp 指向 trapframe 的起始地址（即 SAVE_ALL 之后的 sp）。
    #
    # trapframe 布局（见 kern/trap/trap.h，64 位下共 36 * REGBYTES）：
    #   0  .. 31  : x0..x31 通用寄存器（x2/sp 的旧值由 SAVE_ALL 借 sscratch 补齐）
    #   32        : sstatus
    #   33        : sepc
    #   34        : sbadaddr(stval)
    #   35        : scause
    # ==================================================================

    # (1) 先恢复两个可写 CSR。
    #     RISC-V 不允许"内存 -> CSR"直接搬运，必须先 LOAD 进通用寄存器再 csrw。
    #     这里借 s1(x9) / s2(x18) 当临时寄存器：它们随后会被下面的通用寄存器
    #     恢复覆盖，所以不会破坏最终要恢复的值。
    LOAD s1, 32*REGBYTES(sp)    # s1 = tf->status  (sstatus)
    LOAD s2, 33*REGBYTES(sp)    # s2 = tf->epc     (sepc)
    csrw sstatus, s1            # SPP 决定 sret 返回哪个特权级，SPIE 决定返回后是否开中断
    csrw sepc, s2               # sret 从这里继续执行

    # (2) 恢复全部通用寄存器。
    #     x0(zero) 硬连线为 0，不需要也不能恢复；
    #     x2(sp) 必须放到最后恢复，否则会立刻丢掉 trapframe 基址、后续 LOAD 全部错位。
    LOAD x1, 1*REGBYTES(sp)     # ra
    LOAD x3, 3*REGBYTES(sp)     # gp
    LOAD x4, 4*REGBYTES(sp)     # tp
    LOAD x5, 5*REGBYTES(sp)     # t0
    LOAD x6, 6*REGBYTES(sp)     # t1
    LOAD x7, 7*REGBYTES(sp)     # t2
    LOAD x8, 8*REGBYTES(sp)     # s0/fp
    LOAD x9, 9*REGBYTES(sp)     # s1
    LOAD x10, 10*REGBYTES(sp)   # a0
    LOAD x11, 11*REGBYTES(sp)   # a1
    LOAD x12, 12*REGBYTES(sp)   # a2
    LOAD x13, 13*REGBYTES(sp)   # a3
    LOAD x14, 14*REGBYTES(sp)   # a4
    LOAD x15, 15*REGBYTES(sp)   # a5
    LOAD x16, 16*REGBYTES(sp)   # a6
    LOAD x17, 17*REGBYTES(sp)   # a7
    LOAD x18, 18*REGBYTES(sp)   # s2
    LOAD x19, 19*REGBYTES(sp)   # s3
    LOAD x20, 20*REGBYTES(sp)   # s4
    LOAD x21, 21*REGBYTES(sp)   # s5
    LOAD x22, 22*REGBYTES(sp)   # s6
    LOAD x23, 23*REGBYTES(sp)   # s7
    LOAD x24, 24*REGBYTES(sp)   # s8
    LOAD x25, 25*REGBYTES(sp)   # s9
    LOAD x26, 26*REGBYTES(sp)   # s10
    LOAD x27, 27*REGBYTES(sp)   # s11
    LOAD x28, 28*REGBYTES(sp)   # t3
    LOAD x29, 29*REGBYTES(sp)   # t4
    LOAD x30, 30*REGBYTES(sp)   # t5
    LOAD x31, 31*REGBYTES(sp)   # t6

    # (3) 最后恢复 sp：在此之前 sp 还是"trapframe 基址"，恢复后回到被
    #     打断执行流原本的栈顶，sret 之后就能正常用栈了。
    LOAD x2, 2*REGBYTES(sp)     # sp（必须最后恢复）

    .endm

    .globl __alltraps
__alltraps:
    SAVE_ALL

    #lab3 function1 2413740
    # ==================================================================
    # 按 RISC-V 调用约定，C 函数第一个整型参数放在 a0。
    # SAVE_ALL 执行完后 sp 正好等于刚构造好的 struct trapframe 起始地址，
    # 所以直接把 sp 搬到 a0，就得到了 trap(tf) 唯一需要的实参。
    # ==================================================================
    mv a0, sp                   # a0 = (struct trapframe *)tf
    # 调用 C 语言 Trap 处理函数。trap() 遵循调用约定，返回时 sp 不变
    # （仍指向 trapframe），因此执行流可以直接顺序落入 __trapret。
    jal trap
    # sp should be the same as before "jal trap"

    .globl __trapret
__trapret:
    RESTORE_ALL
    # go back from supervisor call
    sret
 
    .globl forkrets
forkrets:
    # set stack to this new process's trapframe
    move sp, a0
    j __trapret
