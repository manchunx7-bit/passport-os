# Windows PowerShell 版构建脚本（等价于 build.sh，无需 WSL / Git Bash）
#
# 用法（在仓库根目录）:
#   .\build.ps1            本地开发构建，输出到 build\
#   .\build.ps1 release    发布配置构建到 build-public\，合并完整镜像并校验
#   .\build.ps1 clean      清理 build\ 后全量重新编译
#   .\build.ps1 flash      发布配置构建后，仅写入 0x10000 应用分区（保留设备资料）
#   .\build.ps1 fullflash  发布配置构建后，写入 0x0 完整镜像（会清空设备配置！）
#
# ESP-IDF 由 ESP-IDF Installation Manager (EIM) 安装时生成激活脚本；
# 若安装位置不同，用 $env:IDF_PROFILE 指定该脚本路径。
# 烧录端口用 $env:PASSPORT_PORT 指定，例如 $env:PASSPORT_PORT='COM3'。

param(
    [Parameter(Position = 0)]
    [ValidateSet('dev', 'release', 'clean', 'flash', 'fullflash')]
    [string]$Mode = 'dev'
)

$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

$profile = $null
if ($env:IDF_PROFILE) {
    $profile = $env:IDF_PROFILE
} else {
    $found = Get-ChildItem 'C:\Espressif\tools\Microsoft.*.PowerShell_profile.ps1' -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($found) { $profile = $found.FullName }
}
if (-not $profile -or -not (Test-Path $profile)) {
    Write-Error "找不到 EIM 生成的 ESP-IDF 激活脚本。请用 IDF_PROFILE 环境变量指定，例如 `$env:IDF_PROFILE='C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'"
    exit 1
}

Write-Host "==> 载入 ESP-IDF 环境 ($profile)"
Set-ExecutionPolicy -Scope Process Bypass -Force
. $profile 6>$null | Out-Null
$version = (& python "$env:IDF_PATH\tools\idf.py" --version 2>$null | Select-Object -First 1)
if ($version -notmatch 'v5\.5') { Write-Warning "仓库以 ESP-IDF v5.5.3 验证，当前为 $version" }

function Invoke-IdfBuild([string]$BuildDir, [bool]$Public) {
    New-Item -ItemType Directory -Force $BuildDir | Out-Null
    # 每次从 sdkconfig.defaults 重新生成，避免旧配置残留破坏内存预算（与 build.sh 一致）
    Copy-Item sdkconfig.defaults "$BuildDir\sdkconfig" -Force
    $release = if ($Public) { 'ON' } else { 'OFF' }
    Write-Host "==> idf.py build -> $BuildDir (PASSPORT_PUBLIC_RELEASE=$release)"
    idf.py -B $BuildDir `
        "-DSDKCONFIG=$($BuildDir.Replace('\', '/'))/sdkconfig" `
        "-DIDF_TARGET=esp32c3" `
        "-DPASSPORT_PUBLIC_RELEASE=$release" `
        "-DPASSPORT_MUSE_USE_JOLLYBOT=ON" build
    if ($LASTEXITCODE -ne 0) { throw "构建失败" }
}

function Invoke-ReleaseBuild() {
    Invoke-IdfBuild 'build-public' $true
    idf.py -B build-public merge-bin -o FoloToy-AI-Passport-full.bin
    if ($LASTEXITCODE -ne 0) { throw "合并镜像失败" }
    python tools/verify_firmware.py build-public --public
    if ($LASTEXITCODE -ne 0) { throw "固件校验失败" }
}

function Invoke-Flash([bool]$Full) {
    if (-not $env:PASSPORT_PORT) {
        Write-Error '请先用 $env:PASSPORT_PORT 指定串口，例如 $env:PASSPORT_PORT=''COM3'''
        exit 1
    }
    $port = $env:PASSPORT_PORT
    $esptool = "$env:IDF_PATH\components\esptool_py\esptool\esptool.py"
    $common = @('--chip', 'esp32c3', '-p', $port, '-b', '460800', '--before', 'default_reset', '--after', 'hard_reset', 'write_flash')
    if ($Full) {
        Write-Host "==> 写入完整镜像 0x0 到 $port（会清空设备配置）"
        python $esptool @common --flash_mode dio --flash_size 8MB --flash_freq 80m 0x0 build-public\FoloToy-AI-Passport-full.bin
    } else {
        Write-Host "==> 仅写入应用分区 0x10000 到 $port（保留 Wi-Fi / 名片 / 设置）"
        python $esptool @common 0x10000 build-public\passport-os.bin
    }
    if ($LASTEXITCODE -ne 0) { throw "烧录失败" }
}

switch ($Mode) {
    'clean' {
        Write-Host '==> 清理构建目录'
        if (Test-Path build) { Remove-Item -Recurse -Force build }
        Invoke-IdfBuild 'build' $false
    }
    'dev' {
        Invoke-IdfBuild 'build' $false
    }
    'release' {
        Invoke-ReleaseBuild
    }
    'flash' {
        Invoke-ReleaseBuild
        Invoke-Flash $false
    }
    'fullflash' {
        Invoke-ReleaseBuild
        Invoke-Flash $true
    }
}

Write-Host '==> 完成'
