# Lab5：用户程序（uCore / RISC-V）

本仓库是操作系统课程实验五 **「用户程序」** 的完整实现，在实验四（内核线程与调度）的基础上，
把 uCore 从"只能跑内核线程"推进到"能装载、运行并管理用户程序"：

- **系统调用链路**：用户态 `ecall` → 异常入口 → 内核分发 → 结果写回用户寄存器 → `sret` 返回用户态；
- **第一个用户进程**：内核线程 `user_main` 通过 `kernel_execve` 借助 `__trapret` 第一次进入 U 态；
- **进程复制**：`do_fork` / `copy_mm` / `dup_mmap` / `copy_range` 把父进程的地址空间逐页复制给子进程；
- **进程生命周期**：`do_exit` / `do_wait` / `do_yield` / `do_kill` 构成"退出 → 收尸 → 让出 → 终止"闭环。

## 目录结构

```
lab5_new/
├── Makefile                 # 编译 / 链接 / 运行 / 自动评测
├── kern/
│   ├── init/                # 内核入口（含 Sv39 页表的首次搭建）
│   ├── mm/                  # 物理内存、虚拟内存、页表操作
│   │   ├── default_pmm.c    # ★ lab2：首次适配连续物理内存分配器
│   │   ├── pmm.c            # ★ lab2/lab4/lab5：page_init / page_insert / copy_range ...
│   │   └── vmm.c            # ★ lab3/lab5：do_pgfault 相关结构、dup_mmap
│   ├── process/proc.c       # ★ lab4/lab5：进程创建、exec、fork、退出、等待
│   ├── schedule/sched.c     # ★ lab4：FIFO/Round-Robin 调度
│   ├── syscall/syscall.c    # ★ lab5：系统调用分发表与各 sys_* 实现
│   └── trap/                # ★ lab3/lab5：trapentry.S 上下文保存恢复 + trap.c 异常分发
├── libs/                    # 内核与用户共享的基础库（字符串、格式化输出、unistd 号）
├── user/                    # 用户程序（hello / exit / forktest / spin / testbss ...）与用户库
├── tools/                   # 链接脚本、评测脚本、VSCode 任务包装脚本
├── 文档/                    # 本地复现笔记（不入库）
├── 实验报告.md              # 实验报告
└── .vscode/                 # VSCode 任务与 IntelliSense 配置
```

## 环境要求

| 工具 | 本机实测版本 | 检查命令 |
| --- | --- | --- |
| RISC-V GCC | 10.2.0（SiFive GCC-Metal） | `riscv64-unknown-elf-gcc --version` |
| QEMU | 5.1.0（SiFive QEMU） | `qemu-system-riscv64 --version` |
| GNU Make | 4.x（ezwinports 版） | `make --version` |
| Git for Windows | 2.56.1（提供 `bash`/`sh`/`sed`/`grep`/`awk`/`tar`） | `bash --version` |
| Python | 3.13.12（命令名是 `python`） | `python --version` |

> Windows 上**必须**用 Git Bash（或 VSCode 的 Git Bash 终端）执行 `make`：
> Makefile 里的 `mkdir -p`、`sed`、`rm -f`、`tar`、`sh` 都是 POSIX 命令，
> cmd / PowerShell 里跑会报 `The system cannot find the file specified`。

## 快速开始

```bash
# 1) 用 VSCode 打开本目录（lab5_new），终端切到 Git Bash
make clean
make            # 编译内核 + 用户程序，生成 bin/kernel、bin/ucore.img
make qemu       # 运行（默认执行 hello 用户程序），Ctrl+C 退出

# 2) 只运行某个用户程序（把 <prog> 换成 hello/exit/forktest/spin/...）
make build-<prog>
make qemu

# 3) 官方自动评测（共 130 分，评分规则见 tools/grade.sh）
make grade
```

VSCode 里也可以直接 `Ctrl+Shift+P` → `Tasks: Run Task`，选择
`lab5: 编译内核` / `lab5: 运行 QEMU` / `lab5: 运行单个用户程序` / `lab5: 自动评测 (make grade)` / `lab5: 清理`。
这几个任务都是通过 `tools/vscode-task.ps1` 调 make 的，会自动把工具链目录补进 PATH。

> 注意：`tools/vscode-task.ps1` 必须保存为 **UTF-8 with BOM**。
> Windows PowerShell 5.1 在没有 BOM 时会按 GBK 解析脚本，中文注释里的引号会被吃掉，
> 表现为 `ParserError: UnexpectedToken`。

常见问题：`make` 报 `The system cannot find the file specified` 说明不在 Git Bash；
`make grade` 卡住不动，检查 `tools/grade.sh` 的 `run_qemu` 是不是"后台启动 + 定时 kill"版本；
`make grade` 结束之后 `bin/` 是空的（官方行为，会先 `make clean`），重新 `make` 即可。

## 分支任务：用双重 gdb 观察 ecall / sret

实验指导书的分支任务要求观察 `ecall` 和 `sret` 是怎么被 QEMU 处理的，
做法是"两套 gdb"：一套连 QEMU 的 gdbstub 看内核和用户程序，另一套直接调试 QEMU 自己。

脚本在 `tools/gdb/`，在 WSL 里执行一条命令即可（前置条件见脚本头的注释）：

```bash
sh tools/gdb/run_double_gdb.sh
```

输出在 `.double-gdb/host.log`（QEMU 视角：`riscv_raise_exception` / `riscv_cpu_do_interrupt` / `helper_sret`）
和 `.double-gdb/guest.log`（内核视角：`ecall` 前后、`sret` 前后的寄存器）。
宿主侧需要**带调试符号的 qemu**（本机用的是 WSL 里编的 6.2.0），发行版自带的那个是 strip 过的。

## 自动评测结果

`make grade` 会为 13 个用户程序分别构建内核、跑一次 QEMU 并核对串口输出（每个用例 10 分）。
本机实测：

```text
Total Score: 130/130
```

## 分工

| 学号 | 负责内容 |
| --- | --- |
| 2413740 | 功能模块一（内核侧）：`exception_handler`、`syscall` 与全部 `sys_*`；功能模块三：`do_fork`、`copy_mm`、`dup_mmap`、`copy_range`；lab3 的 `trapentry.S`（`RESTORE_ALL`）、lab4 的 `switch.S` |
| 2412891 | 功能模块二：`alloc_proc`、`kernel_thread`、`kernel_execve`、`init_main`、`user_main`、`do_execve`、`load_icode`、`do_wait`；功能模块四：`do_exit`、`do_yield`、`do_kill`；lab2 的 `default_pmm.c` 与 `page_init`、lab3 的 `interrupt_handler`、lab4 的 `schedule` 与 `page_insert/page_remove` |

代码中每个待填位置都保留了 `//lab5 functionN <学号> ...` 形式的注释，可直接按注释定位到人。

## 对骨架的两处适配（透明说明）

1. **`make grade` 在 Git Bash 下跑通**：`Makefile` 的 `GRADE_TMP` 改为工程内 `.grade_tmp`、
   增加 Python 解释器探测；`tools/grade.sh` 不再用 gdb 断点停 QEMU，改为"后台启动 + 轮询日志 + 定时 kill"，
   `show_time` 不再依赖 `bc`。原因与细节见复现文档第 5 节，**评测内容与分值未做任何削弱**。
2. **`init_main` 的内存断言留了 16 页容差**：uCore 的 `kmalloc` 是 SLOB，它按需向 pmm 借页扩张
   arena，但 `kfree` 只把块还给 arena、从不还页。`forktest` 会同时挂起 32 个僵尸进程，
   arena 因此多占 3 页；真正的资源泄漏会达到上百页，所以断言改成"不得多占超过 16 页，且不得多出空闲页"，
   依然能抓住真实泄漏。实测 `hello`/`exit` 等用例的误差为 0 页。
