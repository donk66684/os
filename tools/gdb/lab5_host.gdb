# ==================================================================
# Lab5 分支任务：宿主侧 gdb（调试 QEMU 自身，模拟器视角）
#   在 WSL 里由 run_double_gdb.sh 调用
#   作用：启动带调试符号的 qemu-system-riscv64，观察它如何"软件模拟"硬件
#         完成 ecall 的陷入和 sret 的返回
# ==================================================================
set auto-load off
set auto-load python-scripts off
set auto-load libthread-db off
set auto-load local-gdbinit off
set auto-load safe-path /nonexistent
set pagination off
set confirm off
set breakpoint pending on
handle SIGPIPE nostop noprint

# QEMU 的启动参数：-S 先停下来等客体 gdb 连接，-gdb tcp::1234 开 gdbstub
set args -machine virt -nographic -bios default \
  -kernel /mnt/d/Study/OS/Lab/Lab5/lab5/lab5_new/bin/ucore.img \
  -S -gdb tcp::1234 -monitor none \
  -serial file:/mnt/d/Study/OS/Lab/Lab5/lab5/lab5_new/.gdb-serial.txt

set $exc_seen = 0
set $trap_seen = 0
set $sret_seen = 0

# ---- 观测点 1：ecall 触发异常，进入 QEMU 的异常注入 helper ----
# guest 执行 ecall 时，TCG 翻译出来的代码会调用这个 helper。
# 用 env->priv == 0 过滤，只看"用户态发起的 ecall"；
# 内核里的 SBI 调用（sbi_console_putchar 之类）也是 ecall，但那时 priv == 1。
break riscv_raise_exception if env->priv == 0
commands
  silent
  set $exc_seen = $exc_seen + 1
  if $exc_seen <= 3
    printf "\n[HOST-1] riscv_raise_exception: exception=%d, pc=0x%lx\n", exception, pc
    printf "[HOST-1] env->pc=0x%lx  env->priv=%d(0=U,1=S,3=M)  env->mstatus=0x%lx\n", env->pc, env->priv, env->mstatus
    printf "[HOST-1] 调用栈（注意 code_gen_buffer / cpu_tb_exec）：\n"
    bt 5
  end
  continue
end

# ---- 观测点 2：QEMU 在 cpu_helper.c 里"造"出这次 S 态陷入 ----
# 1091 行就是 env->sepc = env->pc；用 env->pc == 0x8000a2 只看用户态那条 ecall
break /home/kali123/qemu-6.2.0/target/riscv/cpu_helper.c:1091 if env->pc == 0x8000a2
commands
  silent
  set $trap_seen = $trap_seen + 1
  if $trap_seen <= 2
    printf "\n[HOST-2] riscv_cpu_do_interrupt: S 态陷入合成（cpu_helper.c:1086~1094）\n"
    printf "[HOST-2] cause=%d（8 = U-ECALL）  env->priv=%d（0 表示刚才在 U 态）\n", cause, env->priv
    printf "[HOST-2] env->pc=0x%lx  env->stvec=0x%lx（即内核 __alltraps）\n", env->pc, env->stvec
    printf "[HOST-2] 前几条已经执行：scause 已写成 0x%lx，mstatus 已更新为 0x%lx（SPIE 记下旧 SIE，SIE 清零，SPP 记下旧 priv）\n", env->scause, env->mstatus
    printf "[HOST-2] 即将执行 env->sepc = env->pc：sepc 从 0x%lx 变成 0x%lx，随后 pc <- stvec\n", env->sepc, env->pc
  end
  continue
end

# ---- 观测点 3：sret 的模拟 ----
# 用 sepc == 0x8000a6 过滤（这条 sret 正是从我们的系统调用返回）
break helper_sret if env->sepc == 0x8000a6
commands
  silent
  set $sret_seen = $sret_seen + 1
  if $sret_seen <= 2
    printf "\n[HOST-3] helper_sret: env->sepc=0x%lx  env->priv=%d（1 表示当前在 S 态）\n", env->sepc, env->priv
    printf "[HOST-3] env->mstatus=0x%lx  SPP=%d  SPIE=%d  SIE=%d\n", env->mstatus, \
      (int)((env->mstatus >> 8) & 1), (int)((env->mstatus >> 5) & 1), (int)((env->mstatus >> 1) & 1)
    printf "[HOST-3] 即将执行：priv<-SPP(=0，回 U 态), SIE<-SPIE, SPP<-0, SPIE<-1, pc<-sepc\n"
    printf "[HOST-3] 调用栈：\n"
    bt 5
  end
  continue
end

run
