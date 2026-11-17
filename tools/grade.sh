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

## 说明（本实验对官方脚本的改动汇总）
##
## 改动 1：不再用 gdb 断点来"确定性地"结束 QEMU。
##   官方 run_qemu 会以 -S 启动 QEMU，再用 gdb 在 $brkfun 上下断点，
##   断点命中后 kill QEMU。但这条路径有两处与本实验不兼容：
##     (a) 断点地址换算是 x86 时代的 `sed 's/^c0/00/g'`；
##         本实验内核在 Sv39 下运行于 VA=0xffffffffc0xxxxxx，
##         该 sed 不产生任何变化，物理地址算不出来；
##     (b) 一旦断点没能真正插进去，`gdb -batch -x` 里的 continue 会永久阻塞，
##         整个 make grade 卡死（本机实测就是卡在这里）。
##   现在改成用 coreutils 的 timeout 给 QEMU 一个硬性时间上限，
##   让它在前台跑满 $timeout 秒后被杀，日志总是完整的。
##
## 改动 2：show_time 不再依赖 bc。
##   Git Bash 默认没有 bc，原实现会打印 "()s" 并向终端喷一行 command not found。
##   这里用 awk 计算耗时（awk 本来就是本脚本的必需依赖）。
##
## 改动 3：GRADE_TMP 由 Makefile 指定为工程内的 .grade_tmp（见 Makefile 的 grade 目标），
##   以避开 MSYS 的 /tmp 与原生 Windows python 之间的路径语义差异。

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
# 本实验的测试全部在 QEMU 启动后 1 秒内跑完，10 秒的时间上限已有 10 倍以上余量，
# 又不会让 `make grade` 白等半分钟。
default_timeout=10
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
    # Run qemu with serial output redirected to $qemu_out.
    #
    # 这里不再使用 gdb 断点（见文件开头"改动 1"），而是用
    # "后台启动 + 定时 kill" 给 QEMU 一个时间上限。
    #
    # 为什么不用 coreutils 的 timeout 命令：
    #   在 Windows 上 PATH 里的 timeout 往往是 C:\Windows\System32\timeout.exe
    #   （Windows 自带的"等待若干秒"命令），参数语义与 GNU timeout 完全不同，
    #   直接用会得到 "无效语法" 并让 QEMU 根本没启动（本机实测）。
    #   用纯 shell 的后台 + kill 就没有这种跨平台歧义。
    #
    # 提前结束：内核 panic 后进入 kmonitor 就不会再有任何有意义的输出，
    # 一旦在日志里看到 kmonitor 的欢迎语就可以立刻收工，不必等满 $timeout。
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
        if $grep -q 'Welcome to the kernel debug monitor' $qemu_out 2> /dev/null; then
            break
        fi
    done

    kill $pid > /dev/null 2>&1
    # on OS X / MSYS, killing the shell's child is not always enough; make sure
    wait $pid 2> /dev/null
}

build_run() {
    # usage: build_run <tag> <args>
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

    # now run qemu and save the output
    run_qemu

    show_time

    cp $qemu_out .`echo $tag | tr '[:upper:]' '[:lower:]' | sed 's/ /_/g'`.log
}

check_result() {
    # usage: check_result <tag> <check> <check args...>
    show_check_tag "$1"
    shift

    # give qemu some time to run (for asynchronous mode)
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
    # usage: run_test [-tag <tag>] [-Ddef...] [-check <check>] checkargs ...
    tag=
    check=check_regexps
    while true; do
        select=
        case $1 in
            -tag)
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

    $make $makeopts touch > /dev/null 2>&1
    build_run "$tag" "$defs"

    check_result 'check result' "$check" "$@"
}

quick_run() {
    # usage: quick_run <tag> [-Ddef...]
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
    # usage: quick_check <tag> checkargs ...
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

## 不使用 gdb 断点（见文件开头"改动 1"），QEMU 由 timeout 限时结束
brkfun=

run_qemu

## check now!!

# quick_run 'Check VMM'

pts=10
quick_check 'check PMM'                                     \
    '[Test PMM] PASS'

pts=10
quick_check 'check Process Create'                          \
    '[Test Process Create] PASS'

pts=10
quick_check 'check Schedule'                                \
    '[Test Schedule] PASS'                                   \
    'this initproc, pid = 1, name = "init"'                 \
    'To U: "Hello world!!".'                                \
    'To U: "en.., Bye, Bye. :)"'

## print final-score
show_final
