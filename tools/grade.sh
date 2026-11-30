#!/bin/sh

verbose=false
if [ "x$1" = "x-v" ]; then
    verbose=true
    out=/dev/stdout
    err=/dev/stderr
else
    out=/dev/null
    err=/dev/null
fi

## make & makeopts
if gmake --version > /dev/null 2>&1; then
    make=gmake;
else
    make=make;
fi

makeopts="--quiet --no-print-directory -j"

make_print() {
    echo `$make $makeopts print-$1`
}
echo `$make`

## command tools
awk='awk'
bc='bc'
date='date'
grep='grep'
rm='rm -f'
sed='sed'

## symbol table
sym_table='obj/kernel.sym'

## gdb & gdbopts
gdb="$(make_print GDB)"
gdbport='1234'

gdb_in="$(make_print GRADE_GDB_IN)"

## qemu & qemuopts
qemu="$(make_print qemu)"

qemu_out="$(make_print GRADE_QEMU_OUT)"

if $qemu -nographic -help | grep -q '^-gdb'; then
    qemugdb="-gdb tcp::$gdbport"
else
    qemugdb="-s -p $gdbport"
fi

## default variables
# 每个用例：编译（约 2s）+ 运行 QEMU。内核在用例跑完后会 panic 并停机，
# run_qemu 一旦在串口日志里看到 panic 就立刻收工，所以正常情况下单次运行
# 远小于 10 秒；这里给的 20 秒是"万一卡住"的硬性上限。
default_timeout=20
default_pts=5

pts=5
part=0
part_pos=0
total=0
total_pos=0

## default functions
update_score() {
    total=`expr $total + $part`
    total_pos=`expr $total_pos + $part_pos`
    part=0
    part_pos=0
}

get_time() {
    echo `$date +%s.%N 2> /dev/null`
}

show_part() {
    echo "Part $1 Score: $part/$part_pos"
    echo
    update_score
}

show_final() {
    update_score
    echo "Total Score: $total/$total_pos"
    if [ $total -lt $total_pos ]; then
        exit 1
    fi
}

show_time() {
    t1=$(get_time)
    # 只用 awk 计算秒数（Git Bash 默认没有 bc）。
    # date 不支持 %N 时会输出 "1794894997.N"，先规整成 ".0" 再交给 awk。
    time=`echo "$t0 $t1" | $sed 's/\.N/\.0/g' | $awk '{printf "%.1f", $2 - $1}' 2> /dev/null`
    echo "(${time}s)"
}

show_build_tag() {
    echo "$1:" | $awk '{printf "%-24s ", $0}'
}

show_check_tag() {
    echo "$1:" | $awk '{printf "  -%-40s  ", $0}'
}

show_msg() {
    echo $1
    shift
    if [ $# -gt 0 ]; then
        echo -e "$@" | awk '{printf "   %s\n", $0}'
        echo
    fi
}

pass() {
    show_msg OK "$@"
    part=`expr $part + $pts`
    part_pos=`expr $part_pos + $pts`
}

fail() {
    show_msg WRONG "$@"
    part_pos=`expr $part_pos + $pts`
}

run_qemu() {
    # 说明（本实验对官方脚本的改动）：不再用 gdb 断点来"确定性地"结束 QEMU。
    #   官方做法是以 -S 启动 QEMU，再用 gdb 在 $brkfun 上下断点，命中后 kill。
    #   这条路径有两处与 lab5 不兼容：
    #     (a) 断点地址换算是 x86 时代的 `sed 's/^c0/00/g'`；本实验内核在 Sv39 下
    #         运行于 VA=0xffffffffc0xxxxxx，该 sed 不产生任何变化，物理地址算不出来；
    #     (b) 一旦断点没能真正插进去，`gdb -batch -x` 里的 continue 会永久阻塞，
    #         整个 make grade 卡死。
    #   现在改成"后台启动 + 轮询日志 + 定时 kill"：QEMU 有硬性时间上限，
    #   日志总是完整的，也不会卡死。
    #
    #   为什么不用 coreutils 的 timeout 命令：
    #     Windows 上 PATH 里的 timeout 往往是 C:\Windows\System32\timeout.exe
    #     （"等待若干秒"的 Windows 命令），参数语义完全不同，直接调用会报
    #     "无效语法" 且 QEMU 根本没启动。纯 shell 的"后台 + kill"没有歧义。
    #
    #   提前结束：内核 panic 后进入 kmonitor，不会再有有意义的输出，
    #   日志里出现 kmonitor 的欢迎语即可收工，不必等满 $timeout。
    if [ -z "$timeout" ] || [ $timeout -le 0 ]; then
        timeout=$default_timeout;
    fi

    t0=$(get_time)

    $qemu $qemuopts -serial file:$qemu_out -monitor null -no-reboot \
        > $out 2> $err &
    pid=$!

    elapsed=0
    while [ $elapsed -lt $timeout ]; do
        sleep 1
        elapsed=`expr $elapsed + 1`
        # 内核一旦 panic 就不会再产生任何有意义的输出：此时所有用例的串口
        # 输出都已经写完，立刻收工即可，不必等满 $timeout。
        if $grep -q -e 'kernel panic at' -e 'Welcome to the kernel debug monitor' \
                $qemu_out 2> /dev/null; then
            # 再给 1 秒让最后几行（如 sbi_trap_error 的回显）落盘
            sleep 1
            break
        fi
    done

    kill $pid > /dev/null 2>&1
    # 个别平台上 qemu 对 SIGTERM 不敏感，会导致下面的 wait 永久阻塞，
    # 因此在 Git Bash / Windows 下再兜底强制结束一次（找不到进程也无妨）。
    kill -9 $pid > /dev/null 2>&1
    taskkill //F //IM qemu-system-riscv64.exe > /dev/null 2>&1
    # on OS X / MSYS, killing the shell's child is not always enough; make sure
    wait $pid 2> /dev/null
}

build_run() {
    show_build_tag "$1"
    shift

    if $verbose; then
        echo "$make $@ ..."
    fi
    $make $makeopts $@ 'DEFS+=-DDEBUG_GRADE' > $out 2> $err

    if [ $? -ne 0 ]; then
        echo $make $@ failed
        exit 1
    fi

    run_qemu

    show_time

    cp $qemu_out .`echo $tag | tr '[:upper:]' '[:lower:]' | sed 's/ /_/g'`.log
}

check_result() {
    show_check_tag "$1"
    shift

    if [ ! -s $qemu_out ]; then
        sleep 4
    fi

    if [ ! -s $qemu_out ]; then
        fail > /dev/null
        echo 'no $qemu_out'
    else
        check=$1
        shift
        $check "$@"
    fi
}

check_regexps() {
    okay=yes
    not=0
    reg=0
    error=
    for i do
        if [ "x$i" = "x!" ]; then
            not=1
        elif [ "x$i" = "x-" ]; then
            reg=1
        else
            if [ $reg -ne 0 ]; then
                $grep '-E' "^$i\$" $qemu_out > /dev/null
            else
                $grep '-F' "$i" $qemu_out > /dev/null
            fi
            found=$(($? == 0))
            if [ $found -eq $not ]; then
                if [ $found -eq 0 ]; then
                    msg="!! error: missing '$i'"
                else
                    msg="!! error: got unexpected line '$i'"
                fi
                okay=no
                if [ -z "$error" ]; then
                    error="$msg"
                else
                    error="$error\n$msg"
                fi
            fi
            not=0
            reg=0
        fi
    done
    if [ "$okay" = "yes" ]; then
        pass
    else
        fail "$error"
        if $verbose; then
            exit 1
        fi
    fi
}

run_test() {
    tag=
    prog=
    check=check_regexps
    while true; do
        select=
        case $1 in
            -tag|-prog)
                select=`expr substr $1 2 ${#1}`
                eval $select='$2'
                ;;
        esac
        if [ -z "$select" ]; then
            break
        fi
        shift
        shift
    done
    defs=
    while expr "x$1" : "x-D.*" > /dev/null; do
        defs="DEFS+='$1' $defs"
        shift
    done
    if [ "x$1" = "x-check" ]; then
        check=$2
        shift
        shift
    fi

    if [ -z "$prog" ]; then
        $make $makeopts touch > /dev/null 2>&1
        args="$defs"
    else
        if [ -z "$tag" ]; then
            tag="$prog"
        fi
        args="build-$prog $defs"
    fi

    build_run "$tag" "$args"

    check_result 'check result' "$check" "$@"
}

quick_run() {
    tag="$1"
    shift
    defs=
    while expr "x$1" : "x-D.*" > /dev/null; do
        defs="DEFS+='$1' $defs"
        shift
    done

    $make $makeopts touch > /dev/null 2>&1
    build_run "$tag" "$defs"
}

quick_check() {
    tag="$1"
    shift
    check_result "$tag" check_regexps "$@"
}

## kernel image
osimg=$(make_print ucoreimg)

## swap image
swapimg=$(make_print swapimg)

## set default qemu-options
qemuopts="-machine virt -nographic -bios default -device loader,file=bin/ucore.img,addr=0x80200000"

## set break-function, default is readline
## 本实验已改为"后台启动 + 定时 kill"，不再使用 gdb 断点（见 run_qemu 的说明），
## 因此这里留空。
brkfun=

default_check() {
    pts=7
    check_regexps "$@"

    pts=3
    quick_check 'check output'                                  \
    '[Test Process Create] PASS'                               \
    '[Test Syscall] PASS'                                      \
    '[Test Process Control] PASS'                              \
    'memory management: default_pmm_manager'                    \
    'check_alloc_page() succeeded!'                             \
    'check_pgdir() succeeded!'                                  \
    'check_boot_pgdir() succeeded!'                             \
    'check_vma_struct() succeeded!'                             \
    'check_vmm() succeeded.'                                     \
    '++ setup timer interrupts'
}

## check now!!

run_test -prog 'badsegment' -check default_check                \
        'kernel_execve: pid = 2, name = "badsegment".'          \
        'init check memory pass.'

run_test -prog 'divzero' -check default_check                   \
        'kernel_execve: pid = 2, name = "divzero".'             \
        'value is -1.'                                          \
        'init check memory pass.'

run_test -prog 'softint' -check default_check                   \
        'kernel_execve: pid = 2, name = "softint".'             \
        'all user-mode processes have quit.'                    \
        'init check memory pass.'

pts=10

run_test -prog 'faultread'  -check default_check                \
        'kernel_execve: pid = 2, name = "faultread".'           \
    ! - 'user panic at .*'

run_test -prog 'faultreadkernel' -check default_check           \
        'kernel_execve: pid = 2, name = "faultreadkernel".'     \
    ! - 'user panic at .*'

run_test -prog 'hello' -check default_check                     \
        'kernel_execve: pid = 2, name = "hello".'               \
        'Hello world!!.'                                        \
        'I am process 2.'                                       \
        'hello pass.'

run_test -prog 'testbss' -check default_check                   \
        'kernel_execve: pid = 2, name = "testbss".'             \
        'Making sure bss works right...'                        \
        'Yes, good.  Now doing a wild write off the end...'     \
        'testbss may pass.'                                     \
    ! - 'user panic at .*'

run_test -prog 'pgdir' -check default_check                     \
        'kernel_execve: pid = 2, name = "pgdir".'               \
        'I am 2, print pgdir.'                                  \
        'init check memory pass.'

run_test -prog 'yield' -check default_check                     \
        'kernel_execve: pid = 2, name = "yield".'               \
        'Hello, I am process 2.'                                \
        'Back in process 2, iteration 0.'                       \
        'Back in process 2, iteration 1.'                       \
        'Back in process 2, iteration 2.'                       \
        'Back in process 2, iteration 3.'                       \
        'Back in process 2, iteration 4.'                       \
        'All done in process 2.'                                \
        'yield pass.'

run_test -prog 'badarg' -check default_check                    \
        'kernel_execve: pid = 2, name = "badarg".'              \
        'fork ok.'                                              \
        'badarg pass.'                                          \
        'all user-mode processes have quit.'                    \
        'init check memory pass.'                               \
    ! - 'user panic at .*'

pts=10

run_test -prog 'exit'  -check default_check                     \
        'kernel_execve: pid = 2, name = "exit".'                \
        'I am the parent. Forking the child...'                 \
        'I am the parent, waiting now..'                        \
        'I am the child.'                                       \
      - 'waitpid.*ok.*'                                         \
        'exit pass.'                                            \
        'all user-mode processes have quit.'                    \
        'init check memory pass.'                               \
    ! - 'user panic at .*'

run_test -prog 'spin'  -check default_check                     \
        'kernel_execve: pid = 2, name = "spin".'                \
        'I am the parent. Forking the child...'                 \
        'I am the parent. Running the child...'                 \
        'I am the child. spinning ...'                          \
        'I am the parent.  Killing the child...'                \
        'kill returns 0'                                        \
        'wait returns 0'                                        \
        'spin may pass.'                                        \
        'all user-mode processes have quit.'                    \
        'init check memory pass.'                               \
    ! - 'user panic at .*'

pts=15

run_test -prog 'forktest'   -check default_check                \
        'kernel_execve: pid = 2, name = "forktest".'            \
        'I am child 31'                                         \
        'I am child 19'                                         \
        'I am child 13'                                         \
        'I am child 0'                                          \
        'forktest pass.'                                        \
        'all user-mode processes have quit.'                    \
        'init check memory pass.'                               \
    ! - 'fork claimed to work [0-9]+ times!'                    \
    ! - 'wait stopped early'                                    \
    ! - 'wait got too many'                                     \
    ! - 'user panic at .*'

show_final