# ==================================================================
# Lab5 分支任务：客体侧 gdb（调试 ucore 内核 + 用户程序，1 号视角）
#   作用：停在用户态 syscall() 的 ecall 之前，单步越过它；
#         再停在 __trapret 的 sret 之前，单步越过它。
#   此时宿主侧 gdb 会分别在 QEMU 的 helper 里停下来。
# ==================================================================
set pagination off
set confirm off
set architecture riscv:rv64

file /mnt/d/Study/OS/Lab/Lab5/lab5/lab5_new/bin/kernel
target remote localhost:1234
add-symbol-file /mnt/d/Study/OS/Lab/Lab5/lab5/lab5_new/obj/__user_hello.out

# ---- 1. 停在用户态 syscall() 里的 ecall 之前 ----
break *0x8000a2
continue
printf "\n[GUEST-1] 停在用户态 ecall 之前\n"
printf "[GUEST-1] pc="
p/x $pc
printf "[GUEST-1] a0(系统调用号)="
p/d $a0
printf "[GUEST-1] a1(第一个参数)="
p/d $a1
printf "[GUEST-1] sstatus="
p/x $sstatus
printf "[GUEST-1] SPP="
p (int)(($sstatus & 0x100) >> 8)
x/1i $pc

# ---- 2. 单步越过 ecall：控制流进到内核（QEMU 侧同时命中观测点 1、2）----
stepi
printf "\n[GUEST-2] 单步越过 ecall 之后\n"
printf "[GUEST-2] pc="
p/x $pc
printf "[GUEST-2] scause="
p/x $scause
printf "[GUEST-2] sepc="
p/x $sepc
printf "[GUEST-2] stval="
p/x $stval
printf "[GUEST-2] sstatus="
p/x $sstatus

# ---- 3. 停在 __trapret 的 sret 之前（只认这条系统调用的返回）----
break *(__trapret + 0x56) if $sepc == 0x8000a6
continue
printf "\n[GUEST-3] 停在 __trapret 的 sret 之前\n"
printf "[GUEST-3] pc="
p/x $pc
x/1i $pc
printf "[GUEST-3] sstatus="
p/x $sstatus
printf "[GUEST-3] sepc="
p/x $sepc
printf "[GUEST-3] SPP="
p (int)(($sstatus & 0x100) >> 8)

# ---- 4. 单步越过 sret：回到用户态（QEMU 侧同时命中观测点 3）----
stepi
printf "\n[GUEST-4] 单步越过 sret 之后\n"
printf "[GUEST-4] pc="
p/x $pc
printf "[GUEST-4] sstatus="
p/x $sstatus
printf "[GUEST-4] sscratch(下次陷入用的内核栈顶)="
p/x $sscratch
printf "[GUEST-4] a0(返回值)="
p/d $a0
x/1i $pc

detach
quit
