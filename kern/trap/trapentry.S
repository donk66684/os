#include <riscv.h>

/* ==================================================================
 * lab3 2413740 / lab5 2413740：Trap 上下文保存与恢复（汇编入口）
 * ==================================================================
 * 本文件是 S 态唯一的异常/中断入口，stvec 在 idt_init() 里指向 __alltraps。
 *
 * 用户进程与内核线程的差别就在这里体现：
 *   - 从 U 态陷入时，sp 还是用户栈指针，必须换到该进程的内核栈上才能
 *     保存现场；内核栈地址提前放在 sscratch 里；
 *   - 从 S 态陷入时 sscratch 为 0，说明我们本来就在内核栈上，不用换。
 * 所以 SAVE_ALL 开头用 csrrw 交换 sp 与 sscratch，再靠"sp 是否为 0"
 * 判断刚才来自哪个特权级。
 *
 * lab5 对 RESTORE_ALL 的扩充（本节重点）：
 *   lab3 的 RESTORE_ALL 只考虑"纯内核、无用户态"，返回前不需要给下一次
 *   U 态陷入准备内核栈；lab5 必须支持"S 态 -> U 态"的返回：离开内核前
 *   要把"下次从用户态进来时应该用的内核栈顶"写回 sscratch，否则用户进程
 *   一触发系统调用就会跳到 0 号地址崩掉。
 *   判断依据就是 trapframe 里的 sstatus.SPP：
 *     SPP = 1 -> 返回到 S 态，sscratch 保持 0（表示"我在内核栈上"）；
 *     SPP = 0 -> 返回到 U 态，sscratch = 内核栈顶（sp + 36*REGBYTES）。
 * ================================================================== */

    .altmacro
    .align 2
    .macro SAVE_ALL
    LOCAL _restore_kernel_sp
    LOCAL _save_context

    # If coming from userspace, preserve the user stack pointer and load
    # the kernel stack pointer. If we came from the kernel, sscratch
    # will contain 0, and we should continue on the current stack.
    csrrw sp, sscratch, sp
    # sp 为 0：刚才在内核态，交换后 sp 里是 sscratch 的旧值 0，
    # 需要再从 sscratch 把真正的内核栈指针取回来；
    # sp 不为 0：刚才在用户态，sp 里现在就是内核栈指针，sscratch 里是用户栈指针。
    bnez sp, _save_context

_restore_kernel_sp:
    csrr sp, sscratch
_save_context:
    # 分配 trapframe 空间（32 个通用寄存器 + status/epc/tval/cause 共 36 个字）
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

    # get sr, epc, tval, cause
    # Set sscratch register to 0, so that if a recursive exception
    # occurs, the exception vector knows it came from the kernel
    # csrrw 把 sscratch（旧 sp：来自用户态时是用户栈指针）读进 s0，
    # 同时把 sscratch 清零 —— 这样嵌套 Trap 时可以用 sscratch == 0 判断
    # "本次 Trap 发生在内核态"。
    csrrw s0, sscratch, x0
    csrr s1, sstatus
    csrr s2, sepc
    csrr s3, 0x143 # stval：触发异常时硬件写下的出错地址/指令
    csrr s4, scause

    # 把旧 sp 补写进 gpr.sp 槽位（偏移 2），trapframe 中保存的就是陷入前的真实栈顶
    STORE s0, 2*REGBYTES(sp)
    STORE s1, 32*REGBYTES(sp)
    STORE s2, 33*REGBYTES(sp)
    STORE s3, 34*REGBYTES(sp)
    STORE s4, 35*REGBYTES(sp)
    .endm

    .macro RESTORE_ALL
    LOCAL _save_kernel_sp
    LOCAL _restore_context

    # lab3 function1 2413740：这里是 lab3 中实现的内容，并按 lab5 的要求做扩充
    # （lab3 只考虑纯内核返回，lab5 增加了"返回用户态前备好 sscratch"的分支）

    # (1) 取回 sstatus 与 sepc，用它们决定"返回哪个特权级"
    LOAD s1, 32*REGBYTES(sp)        # s1 = tf->status
    LOAD s2, 33*REGBYTES(sp)        # s2 = tf->epc

    # (2) lab5 新增：根据 SPP 决定要不要给"下一次陷入"准备内核栈
    andi s0, s1, SSTATUS_SPP        # 只留下 SPP 位
    bnez s0, _restore_context       # SPP = 1：返回内核态，sscratch 保持 0

_save_kernel_sp:
    # 返回用户态：把"内核栈顶"放进 sscratch。
    # 当前 sp 指向 trapframe 起始地址，加上 36 个字的长度正好是内核栈顶，
    # 用户进程下一次 ecall 陷入时，SAVE_ALL 就靠它找到内核栈。
    addi s0, sp, 36 * REGBYTES
    csrw sscratch, s0
_restore_context:
    # (3) 恢复两个可写 CSR：sstatus 决定 sret 后的特权级与中断使能，sepc 决定返回地址
    csrw sstatus, s1
    csrw sepc, s2

    # (4) 恢复全部通用寄存器。
    #     x0 恒为 0 不必恢复；x2(sp) 必须最后恢复，否则会丢掉 trapframe 基址。
    LOAD x1, 1*REGBYTES(sp)
    LOAD x3, 3*REGBYTES(sp)
    LOAD x4, 4*REGBYTES(sp)
    LOAD x5, 5*REGBYTES(sp)
    LOAD x6, 6*REGBYTES(sp)
    LOAD x7, 7*REGBYTES(sp)
    LOAD x8, 8*REGBYTES(sp)
    LOAD x9, 9*REGBYTES(sp)
    LOAD x10, 10*REGBYTES(sp)
    LOAD x11, 11*REGBYTES(sp)
    LOAD x12, 12*REGBYTES(sp)
    LOAD x13, 13*REGBYTES(sp)
    LOAD x14, 14*REGBYTES(sp)
    LOAD x15, 15*REGBYTES(sp)
    LOAD x16, 16*REGBYTES(sp)
    LOAD x17, 17*REGBYTES(sp)
    LOAD x18, 18*REGBYTES(sp)
    LOAD x19, 19*REGBYTES(sp)
    LOAD x20, 20*REGBYTES(sp)
    LOAD x21, 21*REGBYTES(sp)
    LOAD x22, 22*REGBYTES(sp)
    LOAD x23, 23*REGBYTES(sp)
    LOAD x24, 24*REGBYTES(sp)
    LOAD x25, 25*REGBYTES(sp)
    LOAD x26, 26*REGBYTES(sp)
    LOAD x27, 27*REGBYTES(sp)
    LOAD x28, 28*REGBYTES(sp)
    LOAD x29, 29*REGBYTES(sp)
    LOAD x30, 30*REGBYTES(sp)
    LOAD x31, 31*REGBYTES(sp)
    # (5) 最后恢复 sp：从用户态陷入时，这里取回的就是用户栈指针
    LOAD x2, 2*REGBYTES(sp)
    .endm

    .globl __alltraps
__alltraps:
    SAVE_ALL

    #lab3 2413740: 填写你在lab3中实现的代码（已与 lab5 的扩充合并）
    # ------------------------------------------------------------------
    # 按 RISC-V 调用约定，C 函数的第一个整型参数放在 a0 中传递。
    # SAVE_ALL 完成后 sp 正好指向刚构造好的 struct trapframe，
    # 因此直接 mv 即可把 tf 指针作为 trap() 的唯一实参。
    mv a0, sp
    jal trap
    # sp should be the same as before "jal trap"

    .globl __trapret
__trapret:
    RESTORE_ALL
    # return from supervisor call
    sret

    .globl forkrets
forkrets:
    # set stack to this new process's trapframe
    move sp, a0
    j __trapret
