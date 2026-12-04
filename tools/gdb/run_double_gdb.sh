#!/bin/sh
# ==================================================================
# Lab5 分支任务：一键复现"双重 gdb"观察 ecall / sret
#   在 WSL（Ubuntu）里执行：  sh tools/gdb/run_double_gdb.sh
#   前置：1) Windows 侧已 make（bin/ucore.img、obj/__user_hello.out 存在）
#         2) WSL 里有带调试符号的 qemu 与宿主 gdb（见文档第 9 节）
#   输出：.double-gdb/host.log（QEMU 视角）、.double-gdb/guest.log（内核视角）
# ==================================================================
PROJ=/mnt/d/Study/OS/Lab/Lab5/lab5/lab5_new
QEMU=/home/kali123/qemu-6.2.0/build-riscv-debug/riscv64-softmmu/qemu-system-riscv64
HOST_GDB=/mnt/d/Study/OS/Lab/Lab2/.gdb-wsl/full/usr/bin/gdb-multiarch
GDB_ROOT=/mnt/d/Study/OS/Lab/Lab2/.gdb-wsl/full
GDB_LIB=/mnt/d/Study/OS/Lab/Lab2/.gdb-wsl/extracted
GUEST_GDB=/home/kali123/riscv-elf-toolchains/bin/riscv64-unknown-elf-gdb
LOG=$PROJ/.double-gdb

if [ ! -f "$PROJ/bin/ucore.img" ]; then
    echo "缺少 bin/ucore.img，请先在 Windows 侧 make"
    exit 1
fi
mkdir -p "$LOG"
rm -f "$LOG/host.log" "$LOG/guest.log" "$PROJ/.gdb-serial.txt"

export LD_LIBRARY_PATH="$GDB_LIB/usr/lib/x86_64-linux-gnu:$GDB_ROOT/usr/lib/x86_64-linux-gnu:/usr/lib/x86_64-linux-gnu:/lib/x86_64-linux-gnu"

"$HOST_GDB" -q -nx -nh \
    -iex "set auto-load off" \
    -iex "set auto-load python-scripts off" \
    -iex "set auto-load libthread-db off" \
    -iex "set auto-load safe-path /nonexistent" \
    -ex "set environment LD_LIBRARY_PATH /usr/lib/x86_64-linux-gnu:/usr/lib" \
    --data-directory="$GDB_ROOT/usr/share/gdb" \
    "$QEMU" -x "$PROJ/tools/gdb/lab5_host.gdb" > "$LOG/host.log" 2>&1 &
HPID=$!

sleep 4
"$GUEST_GDB" -q -nx -batch -x "$PROJ/tools/gdb/lab5_guest.gdb" > "$LOG/guest.log" 2>&1
echo "guest rc=$?"

sleep 1
kill $HPID 2>/dev/null
wait $HPID 2>/dev/null

echo "=================== 宿主侧（QEMU 视角） ==================="
cat "$LOG/host.log"
echo "=================== 客体侧（内核视角） ==================="
cat "$LOG/guest.log"
