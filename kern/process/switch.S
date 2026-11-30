#include <riscv.h>

//lab4 2413740 请补充你在lab4中的代码
/* ==================================================================
 * LAB4 功能模块三：上下文切换 switch_to(from, to)（由 2413740 完成）
 * ==================================================================
 * 参数传递遵循 RISC-V 调用约定：
 *   a0 = from（旧线程的 struct context *）
 *   a1 = to  （新线程的 struct context *）
 *
 * 为什么只保存 ra / sp / s0~s11 这 14 个寄存器？
 *   因为 switch_to 本身是一个普通 C 函数（被 proc_run 调用），编译器会
 *   自动在调用点保存"调用者保存（caller-saved）"寄存器，所以这里只要
 *   负责"被调用者保存（callee-saved）"的那一部分就够了。
 *
 * struct context 的字段顺序（见 kern/process/proc.h）就是这里使用的
 * 偏移顺序：ra, sp, s0, s1, ..., s11，共 14 个槽位。
 *
 * lab5 说明：用户进程的第一次运行同样走这里 —— 它的 context.ra 是
 * forkret，context.sp 是内核栈顶的 trapframe，因此 switch_to 返回后
 * 会进入 forkret -> forkrets -> __trapret，由 sret 回到用户态。
 * ================================================================== */

    .text
    .globl switch_to
switch_to:                      # switch_to(struct context *from, struct context *to)

    # ---------- 1) 把旧线程的现场存到 *from ----------
    STORE ra,  0*REGBYTES(a0)   # 返回地址：切回来时从这里继续执行
    STORE sp,  1*REGBYTES(a0)   # 栈指针：旧线程的内核栈
    STORE s0,  2*REGBYTES(a0)   # s0/fp
    STORE s1,  3*REGBYTES(a0)
    STORE s2,  4*REGBYTES(a0)
    STORE s3,  5*REGBYTES(a0)
    STORE s4,  6*REGBYTES(a0)
    STORE s5,  7*REGBYTES(a0)
    STORE s6,  8*REGBYTES(a0)
    STORE s7,  9*REGBYTES(a0)
    STORE s8, 10*REGBYTES(a0)
    STORE s9, 11*REGBYTES(a0)
    STORE s10,12*REGBYTES(a0)
    STORE s11,13*REGBYTES(a0)

    # ---------- 2) 把新线程的现场从 *to 恢复到寄存器 ----------
    LOAD ra,   0*REGBYTES(a1)   # 新线程的 ra 就是 forkret（首次运行）或上次被切走的位置
    LOAD sp,   1*REGBYTES(a1)   # 新线程的内核栈
    LOAD s0,   2*REGBYTES(a1)
    LOAD s1,   3*REGBYTES(a1)
    LOAD s2,   4*REGBYTES(a1)
    LOAD s3,   5*REGBYTES(a1)
    LOAD s4,   6*REGBYTES(a1)
    LOAD s5,   7*REGBYTES(a1)
    LOAD s6,   8*REGBYTES(a1)
    LOAD s7,   9*REGBYTES(a1)
    LOAD s8,  10*REGBYTES(a1)
    LOAD s9,  11*REGBYTES(a1)
    LOAD s10, 12*REGBYTES(a1)
    LOAD s11, 13*REGBYTES(a1)

    # ---------- 3) 返回 ----------
    # 此时 ra 已经是"新线程的返回地址"：首次运行的线程会跳到 forkret，
    # 之后走 forkrets -> __trapret 把 trapframe 里的寄存器全部恢复并 sret。
    ret
