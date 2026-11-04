#include <riscv.h>

/* *
 * ==================================================================
 * lab3 - Trap 上下文保存与恢复（汇编入口）
 * ==================================================================
 * 本文件是 Trap 的汇编入口，负责在内核栈上构造 / 销毁 struct trapframe，
 * 并把控制流交给 C 语言函数 trap()。整体闭环如下：
 *
 *   Trap 发生
 *     -> 硬件自动保存 sepc / scause / sstatus.SPP，并把 pc 跳到 stvec
 *     -> stvec 指向下面这个 __alltraps 入口
 *     -> __alltraps: SAVE_ALL 把 36 个寄存器保存到当前内核栈（形成 trapframe）
 *     -> mv a0, sp ; jal trap  按 RISC-V 调用约定把 trapframe 指针传给 trap()
 *     -> trap() 内部再分发到 interrupt_handler() / exception_handler()
 *     -> __trapret: RESTORE_ALL 从 trapframe 恢复寄存器与 CSR
 *     -> sret 返回被打断的执行流
 *
 * struct trapframe（见 kern/trap/trap.h）在 64 位下共占 36 * REGBYTES：
 *   偏移 0..31  : x0..x31 通用寄存器（其中 x2/sp 的旧值由 SAVE_ALL 借 sscratch 补齐）
 *   偏移 32     : sstatus
 *   偏移 33     : sepc
 *   偏移 34     : sbadaddr（即 stval）
 *   偏移 35     : scause
 *
 * 关键约束：RESTORE_ALL 必须与 SAVE_ALL 严格镜像，且 sstatus/sepc 的恢复
 * 时机、x2(sp) 的特殊处理都必须与 trapframe 的实际布局保持一致。
 * ==================================================================
 * */

    .macro SAVE_ALL
    # sscratch 暂存 Trap 发生前的 sp：因为紧接着 sp 要向下移动，
    # 而 trapframe 中 gpr.sp 需要保存"移动之前"的栈顶值。
    csrw sscratch, sp

    # 在内核栈上开辟一个 struct trapframe 大小的空间（36 个寄存器槽位）。
    addi sp, sp, -36 * REGBYTES
    # save x registers
    STORE x0, 0*REGBYTES(sp)
    STORE x1, 1*REGBYTES(sp)
    STORE x3, 3*REGBYTES(sp)
    STORE x4, 4*REGBYTES(sp)
    STORE x5, 5*REGBYTES(sp)
    STORE x6, 6*REGBYTES(sp)
    STORE x7, 7*REGBYTES(sp)
    STORE x8, 8*REGBYTES(sp)
    STORE x9, 9*REGBYTES(sp)
    STORE x10, 10*REGBYTES(sp)
    STORE x11, 11*REGBYTES(sp)
    STORE x12, 12*REGBYTES(sp)
    STORE x13, 13*REGBYTES(sp)
    STORE x14, 14*REGBYTES(sp)
    STORE x15, 15*REGBYTES(sp)
    STORE x16, 16*REGBYTES(sp)
    STORE x17, 17*REGBYTES(sp)
    STORE x18, 18*REGBYTES(sp)
    STORE x19, 19*REGBYTES(sp)
    STORE x20, 20*REGBYTES(sp)
    STORE x21, 21*REGBYTES(sp)
    STORE x22, 22*REGBYTES(sp)
    STORE x23, 23*REGBYTES(sp)
    STORE x24, 24*REGBYTES(sp)
    STORE x25, 25*REGBYTES(sp)
    STORE x26, 26*REGBYTES(sp)
    STORE x27, 27*REGBYTES(sp)
    STORE x28, 28*REGBYTES(sp)
    STORE x29, 29*REGBYTES(sp)
    STORE x30, 30*REGBYTES(sp)
    STORE x31, 31*REGBYTES(sp)

    # get sr, epc, badvaddr, cause
    # Set sscratch register to 0, so that if a recursive exception
    # occurs, the exception vector knows it came from the kernel
    # csrrw 把 sscratch（旧 sp）读入 s0，同时把 sscratch 清零，
    # 这样嵌套 Trap 时可通过 sscratch==0 判断"中断发生在内核态"。
    csrrw s0, sscratch, x0
    csrr s1, sstatus
    csrr s2, sepc
    csrr s3, sbadaddr
    csrr s4, scause

    # 把暂存的旧 sp 补写进 gpr.sp 槽位（偏移 2），
    # 这样 trapframe 中保存的就是 Trap 发生前的真实栈顶。
    STORE s0, 2*REGBYTES(sp)
    STORE s1, 32*REGBYTES(sp)
    STORE s2, 33*REGBYTES(sp)
    STORE s3, 34*REGBYTES(sp)
    STORE s4, 35*REGBYTES(sp)
    .endm

    .macro RESTORE_ALL

    #lab3 function1 2413740
    # ------------------------------------------------------------------
    # RESTORE_ALL：SAVE_ALL 的逆操作，从栈顶 trapframe 恢复处理器状态。
    # 进入本宏时约定 sp 指向 trapframe 的起始地址。
    # ------------------------------------------------------------------

    # 1) 先恢复 sstatus 与 sepc 两个可写 CSR。
    #    RISCV 不允许内存与 CSR 直接互传，必须先 LOAD 到通用寄存器再 csrw。
    #    这里借 s1(x9) / s2(x18) 做中转：它们随后会被通用寄存器恢复循环覆盖，
    #    因此不会破坏最终要恢复的值。
    LOAD s1, 32*REGBYTES(sp)    # s1 = tf->status (sstatus)
    LOAD s2, 33*REGBYTES(sp)    # s2 = tf->epc    (sepc)
    csrw sstatus, s1            # 恢复 sstatus：SPP 决定 sret 返回特权级，SPIE 决定中断使能
    csrw sepc, s2               # 恢复 sepc：sret 之后从这里继续执行

    # 2) 恢复全部通用寄存器。
    #    x0(zero) 硬连线为 0，无需恢复；
    #    x2(sp) 必须最后恢复，否则会丢失 trapframe 基址而无法继续取数。
    LOAD x1, 1*REGBYTES(sp)     # ra
    LOAD x3, 3*REGBYTES(sp)     # gp
    LOAD x4, 4*REGBYTES(sp)     # tp
    LOAD x5, 5*REGBYTES(sp)     # t0
    LOAD x6, 6*REGBYTES(sp)     # t1
    LOAD x7, 7*REGBYTES(sp)     # t2
    LOAD x8, 8*REGBYTES(sp)     # s0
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

    # 3) 最后恢复 sp：在此之前 sp 仍指向 trapframe 用于取数；
    #    恢复后 sp 回到被打断执行流原本的栈顶，sret 之后即可正常使用栈。
    LOAD x2, 2*REGBYTES(sp)     # sp（必须最后恢复）

    .endm

    .globl __alltraps
    .align(2)
__alltraps:
    SAVE_ALL

    #lab3 function1 2413740
    # ------------------------------------------------------------------
    # 按 RISC-V 调用约定，C 函数的第一个整型参数放在 a0 中传递。
    # SAVE_ALL 完成后 sp 正好指向刚构造好的 struct trapframe，
    # 因此直接 mv 即可把 tf 指针作为 trap() 的唯一实参。
    # ------------------------------------------------------------------
    mv a0, sp                   # a0 = (struct trapframe *)tf
    # 调用 C 语言 Trap 处理函数 trap(tf)。jal 会把返回地址写入 ra。
    # trap() 遵循调用约定，返回时 sp 与调用前一致（仍指向 trapframe），
    # 所以无需额外恢复 sp，执行流顺序落入下面的 __trapret 即可。
    jal trap
    # sp should be the same as before "jal trap"

    .globl __trapret
__trapret:
    RESTORE_ALL
    # return from supervisor call
    sret
