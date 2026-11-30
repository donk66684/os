# 在 VSCode 任务 / PowerShell 中复现 ucore（Lab5：用户程序）的编译与运行。
#
# 背景：本 Makefile 使用 POSIX shell 语义（mkdir -p、sed、cp、rm、tar 等）。
# Windows 下必须让 make 找到 Git for Windows 提供的 sh.exe / sed.exe，
# 否则会出现 "The system cannot find the file specified" 或 Error 1。
# 本脚本自动探测课程 .tools 与常见 Git 安装位置，补齐 PATH 后调用 make。
#
# 用法：
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/vscode-task.ps1 build
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/vscode-task.ps1 run
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/vscode-task.ps1 grade
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/vscode-task.ps1 clean
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/vscode-task.ps1 <任意 make 目标>
#
# 提示：lab5 可以用 make build-<prog> 只把某个用户程序编进内核，
#       例如 `build-hello` / `build-forktest`，对应 make 目标 build-hello。
param(
    [Parameter(Position = 0)][string]$Target = 'build'
)

$ErrorActionPreference = 'Stop'

# 常见工具目录（可按自己的安装位置增删）
$candidates = @(
    'D:\Study\OS\.tools\riscv-toolchain\riscv64-unknown-elf-toolchain-10.2.0-2020.12.8-x86_64-w64-mingw32\bin',
    'D:\Study\OS\.tools\qemu\riscv-qemu-5.1.0-2020.08.1-x86_64-w64-mingw32\bin',
    'C:\Program Files\Git\usr\bin',
    'C:\Program Files\Git\bin',
    'D:\Application\Git\usr\bin',
    'D:\Application\Git\bin'
)
foreach ($dir in $candidates) {
    if ((Test-Path $dir) -and (($env:PATH -split ';') -notcontains $dir)) {
        $env:PATH = "$dir;$env:PATH"
    }
}

# 依赖检查：缺什么就直接给出可操作的提示
if (-not (Get-Command make -ErrorAction SilentlyContinue)) {
    throw '未找到 make，请安装 GNU make 并加入 PATH。'
}
if (-not (Get-Command riscv64-unknown-elf-gcc -ErrorAction SilentlyContinue)) {
    throw '未找到 riscv64-unknown-elf-gcc，请安装 RISC-V 工具链并加入 PATH。'
}
if (-not (Get-Command sh -ErrorAction SilentlyContinue)) {
    Write-Warning '未找到 sh，Makefile 的 mkdir -p / sed 可能失败；请安装 Git for Windows。'
}
if (-not (Get-Command qemu-system-riscv64 -ErrorAction SilentlyContinue)) {
    Write-Warning '未找到 qemu-system-riscv64，run / grade 目标可能失败。'
}

# 把目标名映射为 make 参数
switch ($Target) {
    { $_ -in @('all', 'build', '') } { $makeArgs = @() }
    'run'   { $makeArgs = @('qemu') }
    'clean' { $makeArgs = @('clean') }
    'grade' { $makeArgs = @('grade') }
    # build-xxx：只把用户程序 xxx 编进内核，然后可以用 run 观察
    { $_ -like 'build-*' } { $makeArgs = @($_) }
    default { $makeArgs = @($Target) }
}

# 切到项目根目录（本脚本位于 <项目根>/tools/）
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    & make @makeArgs
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}
