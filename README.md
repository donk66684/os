# ucore Lab4：进程管理

清华大学操作系统课程实验 Lab4（RISC-V64 / Sv39）完整实现。

本实验在 Lab2/Lab3 的基础上完成两件事：

1. **虚拟内存页操作**：`page_insert` / `page_remove`，让页表真正可建可撤；
2. **内核线程管理**：进程控制块、上下文切换、FIFO 调度器，
   让内核从"单一执行流"变成"能并发运行多个内核线程"。

---

## 1. 小组成员与分工

| 学号 | 姓名 | 负责内容 |
| --- | --- | --- |
| **2413740** | 武智杰 | lab3 沿用（`kern/trap/trapentry.S`、`kern/trap/trap.c`）、**功能模块二**（进程创建及初始化）、**功能模块三上半**（`cpu_idle` / `proc_run`）、`kern/process/switch.S`（`switch_to`） |
| **2412891** | 冯鑫科 | lab2 沿用（`kern/mm/pmm.c::page_init`、`kern/mm/default_pmm.c` best-fit、`kern/mm/best_fit_pmm.h`）、**功能模块一**（虚拟内存页操作）、**功能模块三下半**（`kern/schedule/sched.c::schedule`） |

代码中保留了骨架原有的 `lab2` / `lab3` / `LAB4 functionN` 注释，
并把 `YOUR CODE` 替换为对应学号。

---

## 2. 快速开始

### 2.1 环境要求

| 工具 | 版本 | 本机位置 |
| --- | --- | --- |
| `riscv64-unknown-elf-gcc` | 10.2.0 | `D:\Study\OS\.tools\riscv-toolchain\...\bin` |
| `qemu-system-riscv64` | 5.1.0 | `D:\Study\OS\.tools\qemu\...\bin` |
| GNU make | 4.x | 已在 PATH |
| Git for Windows | — | `D:\Application\Git`（提供 `sh`/`sed`） |
| Python | 3.x | 仅自动评测需要 |

### 2.2 用 VSCode + Git Bash 复现（推荐，也是实验要求的路线）

1. VSCode 打开 **`lab4_new`** 目录；
2. 打开集成终端，把默认终端切成 **Git Bash**
   （`Ctrl+Shift+P` → `Terminal: Select Default Profile` → `Git Bash`）；
3. 在 Git Bash 里依次执行：

```bash
cd /d/Study/OS/Lab/Lab4/lab4/lab4_new
make clean
make
make qemu     # 人眼看现象，Ctrl+C 退出
make grade    # 官方评测，期望 Total Score: 30/30
```

### 2.3 用 VSCode 任务面板（等价，点着跑）

`Ctrl+Shift+P` → `Tasks: Run Task`：

| 任务 | 等价命令 |
| --- | --- |
| `lab4: 编译内核`（也可 `Ctrl+Shift+B`） | `make` |
| `lab4: 运行 QEMU` | `make qemu` |
| `lab4: 自动评测 (make grade)` | `make grade` |
| `lab4: 清理` | `make clean` |

完整的复现过程、实测输出与 Windows/Git Bash 适配说明见 `实验报告.md` 第 4.2 节与第 8 节。

---

## 3. 执行链

```
kern_init -> pmm_init -> pic_init/idt_init -> vmm_init -> proc_init
          -> cpu_idle -> schedule -> proc_run -> switch_to
          -> forkret -> forkrets -> __trapret -> kernel_thread_entry -> fn(arg)
```

- 前半段准备地址空间与页表；
- 后半段让第一个可运行线程真正跑起来。

---

## 4. 预期输出

普通运行（`make qemu`）：

```text
memory management: default_pmm_manager(best-fit)
physical memory map:
  memory: 0x0000000008000000, [0x0000000080000000, 0x0000000087ffffff].
check_alloc_page() succeeded!
check_pgdir() succeeded!
check_boot_pgdir() succeeded!
use SLOB allocator
kmalloc_init() succeeded!
check_vma_struct() succeeded!
check_vmm() succeeded.
++ setup timer interrupts
this initproc, pid = 1, name = "init"
To U: "Hello world!!".
To U: "en.., Bye, Bye. :)"
kernel panic at kern/process/proc.c:208:
    process exit!!.
```

> 最后的 `process exit!!.` **是 Lab4 骨架的预期行为**：
> `init_main()` 返回后 `kernel_thread_entry` 会 `jal do_exit`，
> 而 Lab4 的 `do_exit()` 就是一句 `panic("process exit!!.\n")`，
> 真正的进程退出与回收属于后续实验。

自动评测（`make grade`，官方目标）：

```text
  -check PMM:                                OK
  -check Process Create:                     OK
  -check Schedule:                           OK
Total Score: 30/30
```

> `make grade` 会先 `make clean`，并在临时副本 `.grade_tmp` 里编译，
> 结束后删除该目录。所以跑完评测后 `bin/` 是空的，要再看 `make qemu` 需重新 `make`。

---

## 5. 目录结构

```
lab4_new/
├── Makefile                       # 编译 / 链接 / 生成 ucore.img
├── 实验报告.md                     # 实验报告
├── README.md                      # 本文件
├── .vscode/                       # VSCode 任务与 IntelliSense 配置
│   ├── tasks.json
│   └── c_cpp_properties.json
├── kern/
│   ├── debug/                     # 断言、panic、内核信息、调试监视器
│   ├── driver/                    # 控制台、时钟、DTB、中断控制器
│   ├── init/                      # entry.S（Sv39 大页映射）、init.c（kern_init）
│   ├── libs/                      # 内核版 printf / readline
│   ├── mm/                        # 物理内存、页表、VMA、kmalloc
│   │   ├── pmm.c                  #   ★ page_init / page_insert / page_remove
│   │   ├── default_pmm.c          #   ★ best-fit 连续物理内存分配
│   │   └── best_fit_pmm.h         #   ★ lab2 头文件
│   ├── process/                   # ★ proc.c / proc.h / entry.S / switch.S
│   ├── schedule/                  # ★ sched.c（FIFO / Round-Robin）
│   ├── sync/                      # local_intr_save / local_intr_restore
│   └── trap/                      # ★ trapentry.S / trap.c
├── libs/                          # 通用库（字符串、printf、list、riscv CSR 宏）
└── tools/                         # 构建脚本、评测注入、VSCode 任务脚本
```

★ = 本次实验实现或补全的文件。

---

## 6. 关键设计点速查

| 主题 | 要点 |
| --- | --- |
| `page_insert` | 不能简单覆盖旧项：同页要退回多加的引用，异页要先 remove；失败返回 `-E_NO_MEM` 且不留半完成映射 |
| `page_remove` | 幂等；用 `get_pte(create=0)`，NULL 时静默返回 |
| `alloc_proc` | 每个字段显式初始化，`context` 必须 `memset`（否则 `idleproc->context.ra != 0`） |
| `proc_init` | idleproc 复用当前现场（`kstack = bootstack`、`tf = NULL`、`need_resched = 1`） |
| `kernel_thread` | 用 trapframe 模板把函数包装成线程；`status` 置 SPP/SPIE、清 SIE |
| `copy_thread` | `context.ra = forkret`、`context.sp = trapframe`，把"新线程启动"归约成一次 trap 返回 |
| `schedule` | 当前是 idleproc 从表头找，否则从自己下一个找（RR）；找不到退回 idleproc；全程关中断 |
| `proc_run` | satp 必须按 Sv39 写（**不能用 `lsatp()`**），换页表后 `flush_tlb()` |
| `switch_to` | 只保存 `ra/sp/s0~s11` 共 14 个 callee-saved 寄存器 |

---

## 7. 说明

- **复现路线统一为 VSCode 的 Git Bash 终端 + `make grade`**。
  为了让它在这台 Windows 机器上真正跑通，`Makefile` 的 `grade` 目标与
  `tools/grade.sh` 做了最小适配（Python 解释器探测、临时目录改为工程内 `.grade_tmp`、
  去掉会挂死的 gdb 断点、`show_time` 不再依赖 `bc`）。
  四处改动的原因与前后对比见 `实验报告.md` 第 4.2 节，**评测项、分值与断言均未削弱**。
- 编译时 `kern/mm/kmalloc.c:92` 的一条 `-Wint-conversion` 警告来自**骨架自带代码**，
  不影响功能，保持原样。
- `tools/vscode-task.ps1`（任务面板用）保存为 **UTF-8 with BOM**，
  Windows PowerShell 5.1 才能正确解析其中的中文。
- `CMakeLists.txt` 是骨架里的历史遗留文件，实际构建走 `Makefile`。
