/* ==================================================================
 * 内核线程的"统一入口"（2413740 负责的功能模块二所依赖的关键汇编片段）
 * ==================================================================
 * kernel_thread() 在构造 trapframe 模板时做了三件事：
 *     tf.gpr.s0 = fn      —— 线程要执行的函数入口
 *     tf.gpr.s1 = arg     —— 传给该函数的参数
 *     tf.epc    = kernel_thread_entry
 * 于是新线程第一次被 __trapret 恢复现场并 sret 之后，就会落在这里：
 * 先把 s1(arg) 搬到 a0（RISC-V 的第一个整型参数寄存器），再 jalr s0 调用 fn。
 * 万一 fn 返回，就落到 do_exit 结束这个线程；do_exit 本身的完整实现属于后续实验，
 * 本实验中它只是一句 panic，所以 init_main 返回后内核会停在 "process exit!!."。
 * ================================================================== */
.text
.globl kernel_thread_entry
kernel_thread_entry:        # void kernel_thread(void)
	move a0, s1             # a0 = arg（RISC-V 第一个整型参数）
	jalr s0                 # 调用 fn(arg)，返回地址写入 ra

	jal do_exit             # fn 返回后结束该线程
