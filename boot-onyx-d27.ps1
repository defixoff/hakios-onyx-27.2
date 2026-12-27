<#
.SYNOPSIS
    RAM-only 3-minute boot script for Darwin 27.2 (xnu-12377.121.6) on onyx (SM8735) with Adreno 825 GPU.
.DESCRIPTION
    Nothing is flashed or erased. Stock fastboot boots U-Boot + Darwin 27.2 loader.efi,
    stages system27-prune.apfs (3.98 GiB) and the XNUP payload (kernel + root26-darwin.apfs + cmdline),
    runs XNU for SessionSec seconds (default: 180 = 3 minutes), and automatically fetches the kernel log
    to logs\darwin27-<timestamp>.log when the loader regains control.
#>
param(
    [int]$SessionSec = 180,
    [int]$Cpus = 7,
    [int]$FbHz = 60,
    [switch]$NoGpu,
    [switch]$ForceSystem,
    [string]$ExtraArgs = "",
    [string]$KernelPath = "",
    [string]$RootPath = "",
    [string]$PackOnly = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

$RepoDir   = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir  = Join-Path $RepoDir "build"
$LogsDir   = Join-Path $RepoDir "logs"

$PackOnlyMode = -not [string]::IsNullOrWhiteSpace($PackOnly)
$HasExplicitKernel = -not [string]::IsNullOrWhiteSpace($KernelPath)
$HasExplicitRoot   = -not [string]::IsNullOrWhiteSpace($RootPath)
$IsCandidate       = $HasExplicitKernel -or $HasExplicitRoot

function Resolve-InputFile([string]$Path, [string]$Label) {
    $resolved = (Resolve-Path -LiteralPath $Path).ProviderPath
    if (-not (Test-Path -LiteralPath $resolved -PathType Leaf)) {
        throw "$Label is not a regular file: $resolved"
    }
    return $resolved
}

function Assert-ValidKernelFile([string]$Path) {
    $item = Get-Item -LiteralPath $Path
    if ($item.Length -lt 32) {
        throw "Invalid kernel file (too small: $($item.Length) bytes): $Path"
    }
    $hdr = New-Object byte[] 32
    $fs = [System.IO.File]::OpenRead($Path)
    try {
        $n = $fs.Read($hdr, 0, 32)
    } finally {
        $fs.Dispose()
    }
    if ($n -lt 32) {
        throw "Failed to read Mach-O 64 header from kernel file: $Path"
    }
    if (-not ($hdr[0] -eq 0xCF -and $hdr[1] -eq 0xFA -and $hdr[2] -eq 0xED -and $hdr[3] -eq 0xFE)) {
        $magic = [System.BitConverter]::ToUInt32($hdr, 0)
        throw ("Invalid kernel Mach-O 64 magic 0x{0:X8} (expected CF FA ED FE): {1}" -f $magic, $Path)
    }
    $cputype  = [System.BitConverter]::ToUInt32($hdr, 4)
    $filetype = [System.BitConverter]::ToUInt32($hdr, 12)
    if ($cputype -ne [uint32]0x0100000C) {
        throw ("Invalid kernel CPU type 0x{0:X8} (expected ARM64 0x0100000C): {1}" -f $cputype, $Path)
    }
    if ($filetype -ne [uint32]2) {
        throw ("Invalid kernel Mach-O filetype {0} (expected 2 / MH_EXECUTE; object files .o are not allowed): {1}" -f $filetype, $Path)
    }
}

function Assert-ValidRootFile([string]$Path) {
    $item = Get-Item -LiteralPath $Path
    if ($item.Length -lt 4096) {
        throw "Invalid root APFS image (too small: $($item.Length) bytes): $Path"
    }
    $hdr = New-Object byte[] 36
    $fs = [System.IO.File]::OpenRead($Path)
    try {
        $n = $fs.Read($hdr, 0, 36)
    } finally {
        $fs.Dispose()
    }
    if ($n -lt 36) {
        throw "Failed to read APFS header from root image: $Path"
    }
    $sig = [System.Text.Encoding]::ASCII.GetString($hdr, 32, 4)
    if ($sig -ne "NXSB") {
        throw "Invalid root APFS signature '$sig' at offset 32 (expected 'NXSB'): $Path"
    }
}

$BootImg   = Join-Path $BuildDir "onyx-darwin27-boot.img"
$KernelImg = if ($HasExplicitKernel) { Resolve-InputFile $KernelPath "KernelPath" } else { Join-Path $BuildDir "mach.development.bcm2837" }
$RootImg   = if ($HasExplicitRoot)   { Resolve-InputFile $RootPath   "RootPath"   } else { Join-Path $BuildDir "root26-darwin.apfs" }
$SystemImg = Join-Path $BuildDir "system27-prune.apfs"

if ($PackOnlyMode) {
    if ([System.IO.Path]::IsPathRooted($PackOnly)) {
        $Payload = [System.IO.Path]::GetFullPath($PackOnly)
    } else {
        $Payload = [System.IO.Path]::GetFullPath((Join-Path $PWD.ProviderPath $PackOnly))
    }
} else {
    $Payload = [System.IO.Path]::GetFullPath((Join-Path $env:TEMP ("onyx-d27-payload-" + [Guid]::NewGuid().ToString("N") + ".bin")))
}

# Locate fastboot.exe (prefer PATH / WinGet platform-tools)
$Fastboot = $null
if (-not $PackOnlyMode) {
    $cmd = Get-Command fastboot.exe -ErrorAction SilentlyContinue
    if ($cmd) { $Fastboot = $cmd.Source }
    if (-not $Fastboot) {
        $Fastboot = @(
            "C:\platform-tools\fastboot.exe",
            (Join-Path (Split-Path -Parent $RepoDir) "final_build\tools\fastboot.exe")
        ) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    }
    if (-not $Fastboot) {
        throw "fastboot.exe not found (checked PATH, C:\platform-tools, final_build\tools)."
    }
}

function Write-Step([string]$Msg) {
    Write-Host ""
    Write-Host "==> $Msg" -ForegroundColor Cyan
}

function Invoke-FB {
    param(
        [string[]]$ArgsList,
        [switch]$Live,
        [switch]$IgnoreError
    )
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        if ($Live) {
            & $Fastboot @ArgsList
            $rc = $LASTEXITCODE
            if (-not $IgnoreError -and $rc -ne 0) {
                throw "fastboot $($ArgsList -join ' ') failed with exit code $rc"
            }
            return ""
        }
        $out = & $Fastboot @ArgsList 2>&1 | Out-String
        $rc = $LASTEXITCODE
        if (-not $IgnoreError -and $rc -ne 0) {
            throw "fastboot $($ArgsList -join ' ') failed (exit $rc):`n$out"
        }
        return $out.Trim()
    } finally {
        $ErrorActionPreference = $prevEap
    }
}

function Get-FBProduct {
    $out = Invoke-FB -ArgsList @("getvar", "product") -IgnoreError
    if ($out -match '(?mi)(?:^|\b)(?:\(bootloader\)\s*)?product:\s*(\S+)') {
        return $Matches[1]
    }
    return ""
}

function Get-FBVar([string]$Name) {
    $out = Invoke-FB -ArgsList @("getvar", $Name) -IgnoreError
    if ($out -match "(?mi)(?:^|\b)(?:\(bootloader\)\s*)?$([regex]::Escape($Name)):\s*([^\r\n]+)") {
        return $Matches[1].Trim()
    }
    return ""
}

function Write-XnupPayload {
    param(
        [string]$OutputPath,
        [string]$KernelPath,
        [string]$RamdiskPath,
        [string]$CmdlineStr
    )
    function Write-Entry([System.IO.BinaryWriter]$Writer, [string]$Name, [byte[]]$Data) {
        $nameBytes = [System.Text.Encoding]::ASCII.GetBytes($Name)
        if ($nameBytes.Length -gt 16) { throw "XNUP entry '$Name' > 16 bytes" }
        $nameField = New-Object byte[] 16
        [System.Array]::Copy($nameBytes, $nameField, $nameBytes.Length)
        $Writer.Write($nameField)
        $Writer.Write([uint32]$Data.Length)
        $Writer.Write([uint32]0)
        $Writer.Write($Data)
        $pad = (16 - ($Data.Length % 16)) % 16
        if ($pad -gt 0) { $Writer.Write((New-Object byte[] $pad)) }
    }

    $kBytes = [System.IO.File]::ReadAllBytes($KernelPath)
    $rBytes = [System.IO.File]::ReadAllBytes($RamdiskPath)
    $cBytes = [System.Text.Encoding]::UTF8.GetBytes($CmdlineStr + "`0")

    $fs = [System.IO.File]::Open($OutputPath, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write)
    try {
        $bw = New-Object System.IO.BinaryWriter($fs)
        try {
            $bw.Write([uint32]0x50554E58) # "XNUP"
            $bw.Write([uint32]0)          # placeholder body size
            Write-Entry $bw "kernel"  $kBytes
            Write-Entry $bw "ramdisk" $rBytes
            Write-Entry $bw "cmdline" $cBytes
            $bw.Write((New-Object byte[] 24)) # end sentinel
            $bw.Flush()

            $total = $fs.Position
            $fs.Seek(4, [System.IO.SeekOrigin]::Begin) | Out-Null
            $bw.Write([uint32]($total - 8))
            $bw.Flush()
            return $total
        } finally { $bw.Dispose() }
    } finally { $fs.Dispose() }
}

# 1. Verify required artifacts
Write-Step "1/6 Checking Darwin 27.2 artifacts"
foreach ($f in @($BootImg, $KernelImg, $RootImg, $SystemImg)) {
    if (-not (Test-Path -LiteralPath $f -PathType Leaf)) {
        throw "Missing required file: $f"
    }
    $item = Get-Item -LiteralPath $f
    Write-Host ("  OK  {0,-28} ({1:N2} MB)" -f $item.Name, ($item.Length / 1MB)) -ForegroundColor Green
}
Assert-ValidKernelFile $KernelImg
Assert-ValidRootFile   $RootImg
$kernelHash = (Get-FileHash -LiteralPath $KernelImg -Algorithm SHA256).Hash.ToLowerInvariant()
$rootHash   = (Get-FileHash -LiteralPath $RootImg -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Host ("  Kernel: {0}" -f $KernelImg) -ForegroundColor Cyan
Write-Host ("          SHA256={0}" -f $kernelHash) -ForegroundColor Gray
Write-Host ("  Root:   {0}" -f $RootImg) -ForegroundColor Cyan
Write-Host ("          SHA256={0}" -f $rootHash) -ForegroundColor Gray
if (-not $PackOnlyMode) {
    Write-Host "  OK  fastboot: $Fastboot" -ForegroundColor Green
}

# 2. Build cmdline & XNUP payload
Write-Step "2/6 Packing XNUP payload (SessionSec=$SessionSec, GPU=$(if ($NoGpu) {'OFF'} else {'ON'}))"
$epoch = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()

$argsList = @(
    "rd=md0",
    "launchd_unsecure_cache=1",
    "bootcpu=1",
    "cpus=$Cpus",
    "cpufreq=1",
    "thermal=2",
    "fast_boot=1",
    "ddr=2",
    "fb_flip=1",
    "fb_scan=0",
    "fb_scanout=0",
    "fb_hz=$FbHz",
    "fb_threads=6",
    "buttons=1",
    "touchscreen=1",
    "backlight=2",
    "bl_backend=dcs",
    "bl_level=850",
    "wifi=1",
    "wifi_again=1",
    "wifi_irq=1",
    "wifi_mac=02:87:35:0a:77:50",
    "identity=7d89ac101327f80e",
    "epoch=$epoch"
)

if ($NoGpu) {
    $argsList += @("gpu=0", "metal=0")
} else {
    $argsList += @(
        "gpu=1",
        "gpu_va=1",
        "adreno_speed=11",
        "gpu_hub_mhz=600",
        "gpu_keep=2",
        "gpu_recover=1",
        "metal=1",
        "metal_m2v=1",
        "tu_autotune_algo=prefer_gmem",
        "tu_autotune_flags=big_gmem,tune_small",
        "tu_big_gmem=2"
    )
}

if ($SessionSec -gt 0) {
    $argsList += "loader_return_after=$SessionSec"
}
if (-not [string]::IsNullOrWhiteSpace($ExtraArgs)) {
    $argsList += $ExtraArgs.Trim()
}

$cmdline = $argsList -join " "
Write-Host "  cmdline ($($cmdline.Length) bytes):" -ForegroundColor Yellow
Write-Host "  $cmdline" -ForegroundColor Gray

$payloadSize = Write-XnupPayload -OutputPath $Payload -KernelPath $KernelImg -RamdiskPath $RootImg -CmdlineStr $cmdline
Write-Host ("  OK  {0} ({1:N2} MB)" -f $Payload, ($payloadSize / 1MB)) -ForegroundColor Green
if ($PackOnlyMode) {
    return
}

# 3. Wait for fastboot device
Write-Step "3/6 Waiting for onyx in fastboot mode"
$serial = ""
while (-not $serial) {
    $devs = Invoke-FB -ArgsList @("devices") -IgnoreError
    $foundSerials = @()
    foreach ($line in ($devs -split "`r?`n")) {
        if ($line -match '^\s*(\S+)\s+fastboot\b') {
            $foundSerials += $Matches[1]
        }
    }
    if ($IsCandidate -and $foundSerials.Count -gt 1) {
        throw "Multiple fastboot devices detected ($($foundSerials -join ', ')). Refusing to run candidate payload."
    }
    if ($foundSerials.Count -ge 1) {
        $serial = $foundSerials[0]
    }
    if (-not $serial) {
        Write-Host -NoNewline "."
        Start-Sleep -Seconds 1
    }
}
Write-Host ""
$product = Get-FBProduct
Write-Host "  Found device: $serial (product=$product)" -ForegroundColor Green

if ($IsCandidate) {
    if ([string]::IsNullOrWhiteSpace($product)) {
        throw "Empty fastboot product for candidate run. Aborting before USB boot/stage."
    }
    if ($product -ne "onyx" -and $product -ne "xnuloader") {
        throw "Unexpected fastboot product '$product' for candidate run (expected 'onyx' or 'xnuloader'). Aborting."
    }
}

# 4. Boot Darwin 27.2 xnuloader if not already resident
$alreadyLoader = if ($IsCandidate) { $product -eq "xnuloader" } else { ($product -eq "xnuloader" -or $serial -eq "xnuloader") }
if ($alreadyLoader) {
    $boardVar = Get-FBVar "board"
    $resVar   = Get-FBVar "result"
    Write-Step "4/6 Already in xnuloader (board=$boardVar, result=$resVar)"
    if ($IsCandidate) {
        if ($boardVar -ne "onyx") {
            throw "Unexpected xnuloader board '$boardVar' (expected 'onyx'). Refusing to send candidate payload."
        }
        if ($resVar -match '(?i)running') {
            throw "A kernel session is currently running (result=$resVar). Refusing automatic 'oem stop' for candidate run."
        }
    } else {
        if ($resVar -match '(?i)running') {
            Write-Host "  Stopping running kernel (oem stop)..." -ForegroundColor Yellow
            Invoke-FB -ArgsList @("oem", "stop") -IgnoreError | Out-Null
            for ($i = 0; $i -lt 15; $i++) {
                Start-Sleep -Seconds 1
                $resVar = Get-FBVar "result"
                if ($resVar -notmatch '(?i)running') { break }
            }
        }
    }
    Write-Host "  NOTE: If xnuloader was booted from an old iOS 16.5 image, reboot to stock fastboot first!" -ForegroundColor Yellow
} else {
    if ($product -and $product -ne "onyx") {
        throw "Unexpected fastboot product '$product' (expected 'onyx'). Aborting."
    }
    Write-Step "4/6 Booting Darwin 27.2 xnuloader (onyx-darwin27-boot.img)"
    Invoke-FB -ArgsList @("boot", $BootImg) -Live
    Write-Host -NoNewline "  Waiting for xnuloader"
    $ready = $false
    for ($i = 0; $i -lt 45; $i++) {
        Start-Sleep -Seconds 1
        Write-Host -NoNewline "."
        $p = Get-FBProduct
        if ($p -eq "xnuloader") { $ready = $true; break }
    }
    Write-Host ""
    if (-not $ready) {
        throw "Timed out waiting for xnuloader after fastboot boot."
    }
    $boardVar = Get-FBVar "board"
    if ($IsCandidate -and $boardVar -ne "onyx") {
        throw "Unexpected xnuloader board '$boardVar' after boot (expected 'onyx'). Refusing to stage candidate payload."
    }
    Write-Host "  OK  xnuloader ready (board=$boardVar)" -ForegroundColor Green
}

# 5. Stage system27-prune.apfs
$skipSystem = $false
if ($alreadyLoader -and -not $ForceSystem) {
    $resVar = Get-FBVar "result"
    if ($resVar -match '(?i)returned|hung|checkpoint|early-exception') {
        $skipSystem = $true
    }
}

if ($skipSystem) {
    Write-Step "5/6 Skipping system27-prune.apfs (already resident in RAM; use -ForceSystem to re-upload)"
} else {
    Write-Step "5/6 Uploading system27-prune.apfs (3.98 GiB) to resident RAM"
    Invoke-FB -ArgsList @("oem", "ramdisk") -Live
    Invoke-FB -ArgsList @("stage", $SystemImg) -Live
    Write-Host "  OK  system27-prune.apfs staged in RAM" -ForegroundColor Green
}

# 6. Stage payload and run Darwin 27.2
Write-Step "6/6 Staging payload and starting Darwin 27.2 (xnu-12377.121.6)"
Invoke-FB -ArgsList @("stage", $Payload) -Live
Invoke-FB -ArgsList @("oem", "run") -Live
Remove-Item -LiteralPath $Payload -Force -ErrorAction SilentlyContinue

Write-Host ""
Write-Host "  Darwin 27.2 started in RAM! (Do NOT run reboot-bootloader from xnuloader.)" -ForegroundColor Green
if ($SessionSec -le 0) {
    Write-Host "  No timer set. Run 'fastboot oem stop' + 'fastboot oem log' + 'fastboot get_staged log.txt' when done." -ForegroundColor Yellow
    exit 0
}

Write-Host "  Waiting $SessionSec s for loader_return_after=$SessionSec (press 'S' to stop early, 'Q' to exit without waiting)..." -ForegroundColor Yellow
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$stoppedEarly = $false
while ($sw.Elapsed.TotalSeconds -lt ($SessionSec + 4)) {
    $rem = [Math]::Max(0, [int][Math]::Ceiling($SessionSec - $sw.Elapsed.TotalSeconds))
    Write-Host -NoNewline ("`r  Elapsed: {0,3}s / {1}s  (remaining: {2,3}s)   " -f [int]$sw.Elapsed.TotalSeconds, $SessionSec, $rem)
    if (-not [Console]::IsInputRedirected -and [Console]::KeyAvailable) {
        $key = [Console]::ReadKey($true)
        if ($key.Key -eq [ConsoleKey]::S) {
            Write-Host ""
            Write-Host "  Early stop requested -> fastboot oem stop" -ForegroundColor Yellow
            Invoke-FB -ArgsList @("oem", "stop") -IgnoreError | Out-Null
            $stoppedEarly = $true
            break
        } elseif ($key.Key -eq [ConsoleKey]::Q) {
            Write-Host ""
            Write-Host "  Exiting without fetching log." -ForegroundColor Yellow
            exit 0
        }
    }
    Start-Sleep -Milliseconds 500
}
Write-Host ""

# Fetch session log
Write-Step "Fetching kernel log from xnuloader"
if (-not (Test-Path -LiteralPath $LogsDir)) {
    New-Item -ItemType Directory -Force -Path $LogsDir | Out-Null
}

for ($i = 0; $i -lt 20; $i++) {
    $resVar = Get-FBVar "result"
    if ($resVar -and $resVar -notmatch '(?i)running') {
        Write-Host "  Loader status: $resVar" -ForegroundColor Green
        break
    }
    Start-Sleep -Seconds 1
}

$stamp   = Get-Date -Format "yyyy-MM-dd_HH-mm-ss"
$logFile = Join-Path $LogsDir "darwin27-$stamp.log"
Invoke-FB -ArgsList @("oem", "log") -Live
Invoke-FB -ArgsList @("get_staged", $logFile) -Live

if (Test-Path -LiteralPath $logFile) {
    $size = (Get-Item -LiteralPath $logFile).Length
    Write-Host ("  OK  Log saved: {0} ({1:N0} bytes)" -f $logFile, $size) -ForegroundColor Green
    Write-Host ""
    Write-Host "--- Last 25 lines of log ---" -ForegroundColor Cyan
    Get-Content -LiteralPath $logFile -Tail 25
} else {
    Write-Host "  WARNING: Log file was not created." -ForegroundColor Red
}
