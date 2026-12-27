<#
.SYNOPSIS
    Offline verification for boot-onyx-d27.ps1 XNUP packing (-PackOnly, no USB/fastboot).
.DESCRIPTION
    Validates syntax of boot-onyx-d27.ps1, packs two inputs (candidate kernel with default root,
    and candidate kernel with explicit root) using -PackOnly, parses the generated XNUP binary
    via BinaryReader, checks SHA256 of extracted kernel/ramdisk and cmdline flags, and tests
    negative cases (.o object file rejected, existing output file not overwritten).
#>
param(
    [Parameter(Mandatory = $true)]
    [string]$KernelPath,
    [string]$RootPath = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

$ToolsDir   = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoDir    = Split-Path -Parent $ToolsDir
$BootScript = Join-Path $RepoDir "boot-onyx-d27.ps1"
$DefaultRoot = Join-Path $RepoDir "build\root26-darwin.apfs"

$ResolvedKernel = (Resolve-Path -LiteralPath $KernelPath).ProviderPath
if (-not (Test-Path -LiteralPath $ResolvedKernel -PathType Leaf)) {
    throw "KernelPath is not a regular file: $ResolvedKernel"
}
$ResolvedRoot = if ([string]::IsNullOrWhiteSpace($RootPath)) {
    (Resolve-Path -LiteralPath $DefaultRoot).ProviderPath
} else {
    (Resolve-Path -LiteralPath $RootPath).ProviderPath
}
if (-not (Test-Path -LiteralPath $ResolvedRoot -PathType Leaf)) {
    throw "RootPath is not a regular file: $ResolvedRoot"
}

$TempRoot  = [System.IO.Path]::GetFullPath($env:TEMP)
$RunId     = [Guid]::NewGuid().ToString("N")
$RunPrefix = "onyx-d27-packtest-$RunId-"
$OwnedTempFiles = New-Object System.Collections.Generic.List[string]

function New-OwnedTempPath([string]$Suffix) {
    $p = [System.IO.Path]::GetFullPath((Join-Path $TempRoot ($RunPrefix + $Suffix)))
    $OwnedTempFiles.Add($p)
    return $p
}

function Get-BytesSha256([byte[]]$Data) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        $hash = $sha.ComputeHash($Data)
        return ([System.BitConverter]::ToString($hash) -replace '-', '').ToLowerInvariant()
    } finally {
        $sha.Dispose()
    }
}

function Assert-ScriptSyntax([string]$ScriptPath) {
    $tokens = $null
    $errors = $null
    [System.Management.Automation.Language.Parser]::ParseFile($ScriptPath, [ref]$tokens, [ref]$errors) | Out-Null
    if ($errors -and $errors.Count -gt 0) {
        $msgs = ($errors | ForEach-Object { "$($_.Extent.StartLineNumber):$($_.Extent.StartColumnNumber) $($_.Message)" }) -join "`n"
        throw "PowerShell syntax error(s) in ${ScriptPath}:`n$msgs"
    }
    Write-Host ("  PASS syntax: {0}" -f $ScriptPath) -ForegroundColor Green
}

function Invoke-PackOnlyScript([string[]]$ScriptArgs) {
    $hasPackOnly = $false
    foreach ($a in $ScriptArgs) {
        if ($a -eq "-PackOnly") { $hasPackOnly = $true; break }
    }
    if (-not $hasPackOnly) {
        throw "Safety guard: refusing to invoke boot-onyx-d27.ps1 without -PackOnly."
    }

    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        $allArgs = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", $BootScript) + $ScriptArgs
        $output = & powershell.exe @allArgs 2>&1 | Out-String
        $code = $LASTEXITCODE
        return [PSCustomObject]@{
            ExitCode = $code
            Output   = $output
        }
    } finally {
        $ErrorActionPreference = $prevEap
    }
}

function Test-XnupBinary {
    param(
        [string]$BinPath,
        [string]$ExpectedKernelSha,
        [string]$ExpectedRootSha,
        [string]$Label
    )

    if (-not (Test-Path -LiteralPath $BinPath -PathType Leaf)) {
        throw "[$Label] Packed payload file not found: $BinPath"
    }

    $fs = [System.IO.File]::OpenRead($BinPath)
    try {
        $br = New-Object System.IO.BinaryReader($fs)
        try {
            $fileLen = $fs.Length
            if ($fileLen -lt 32) {
                throw "[$Label] Payload too small: $fileLen bytes"
            }

            $magic = $br.ReadUInt32()
            if ($magic -ne [uint32]0x50554E58) {
                throw ("[$Label] Bad XNUP magic 0x{0:X8} (expected 0x50554E58)" -f $magic)
            }

            $bodyLen = $br.ReadUInt32()
            if ([int64]$bodyLen -ne ($fileLen - 8)) {
                throw "[$Label] Body length mismatch: header=$bodyLen, fileLen-8=$($fileLen - 8)"
            }

            $expectedOrder = @("kernel", "ramdisk", "cmdline")
            $entries = @{}

            foreach ($expectedName in $expectedOrder) {
                $nameRaw = $br.ReadBytes(16)
                if ($nameRaw.Length -ne 16) {
                    throw "[$Label] Unexpected EOF reading entry name for '$expectedName'"
                }
                $nulIdx = [Array]::IndexOf($nameRaw, [byte]0)
                if ($nulIdx -lt 0) { $nulIdx = 16 }
                $nameStr = [System.Text.Encoding]::ASCII.GetString($nameRaw, 0, $nulIdx)
                for ($i = $nulIdx; $i -lt 16; $i++) {
                    if ($nameRaw[$i] -ne 0) {
                        throw "[$Label] Non-zero byte in name padding for '$nameStr' at offset $i"
                    }
                }
                if ($nameStr -ne $expectedName) {
                    throw "[$Label] Entry order mismatch: got '$nameStr', expected '$expectedName'"
                }

                $dataLen  = $br.ReadUInt32()
                $reserved = $br.ReadUInt32()
                if ($reserved -ne [uint32]0) {
                    throw "[$Label] Non-zero reserved field ($reserved) in entry '$nameStr'"
                }

                $data = $br.ReadBytes([int]$dataLen)
                if ($data.Length -ne [int]$dataLen) {
                    throw "[$Label] Truncated data in entry '$nameStr': got $($data.Length), expected $dataLen"
                }

                $pad = (16 - ([int]$dataLen % 16)) % 16
                if ($pad -gt 0) {
                    $padBytes = $br.ReadBytes($pad)
                    if ($padBytes.Length -ne $pad) {
                        throw "[$Label] Truncated padding in entry '$nameStr'"
                    }
                    for ($i = 0; $i -lt $pad; $i++) {
                        if ($padBytes[$i] -ne 0) {
                            throw "[$Label] Non-zero padding byte in entry '$nameStr' at pad+$i"
                        }
                    }
                }

                $entries[$nameStr] = $data
            }

            $sentinel = $br.ReadBytes(24)
            if ($sentinel.Length -ne 24) {
                throw "[$Label] Truncated 24-byte end sentinel: got $($sentinel.Length) bytes"
            }
            for ($i = 0; $i -lt 24; $i++) {
                if ($sentinel[$i] -ne 0) {
                    throw "[$Label] Non-zero byte in 24-byte end sentinel at offset $i"
                }
            }

            if ($fs.Position -ne $fs.Length) {
                throw "[$Label] Extra trailing bytes after terminator: pos=$($fs.Position), len=$($fs.Length)"
            }

            $actualKernelSha = Get-BytesSha256 $entries["kernel"]
            if ($actualKernelSha -ne $ExpectedKernelSha) {
                throw "[$Label] Kernel SHA256 mismatch: packed=$actualKernelSha, input=$ExpectedKernelSha"
            }

            $actualRootSha = Get-BytesSha256 $entries["ramdisk"]
            if ($actualRootSha -ne $ExpectedRootSha) {
                throw "[$Label] Ramdisk SHA256 mismatch: packed=$actualRootSha, input=$ExpectedRootSha"
            }

            $cmdBytes = $entries["cmdline"]
            if ($cmdBytes.Length -lt 1 -or $cmdBytes[$cmdBytes.Length - 1] -ne 0) {
                throw "[$Label] Cmdline entry is not NUL-terminated"
            }
            $cmdline = [System.Text.Encoding]::UTF8.GetString($cmdBytes, 0, $cmdBytes.Length - 1)

            $retExact = [regex]::Matches($cmdline, '(?:^|\s)loader_return_after=120(?:\s|$)').Count
            $retAny   = [regex]::Matches($cmdline, '(?:^|\s)loader_return_after=\S+').Count
            if ($retExact -ne 1 -or $retAny -ne 1) {
                throw "[$Label] Expected loader_return_after=120 exactly once (exact=$retExact, any=$retAny) in cmdline: $cmdline"
            }
            if ($cmdline -notmatch '(?:^|\s)cpus=7(?:\s|$)') {
                throw "[$Label] Expected cpus=7 in cmdline: $cmdline"
            }

            Write-Host ("  PASS {0}: len={1:N0} bytes, kernel={2}.., ramdisk={3}.., loader_return_after=120, cpus=7" -f `
                $Label, $fileLen, $actualKernelSha.Substring(0, 12), $actualRootSha.Substring(0, 12)) -ForegroundColor Green
        } finally {
            $br.Dispose()
        }
    } finally {
        $fs.Dispose()
    }
}

try {
    Write-Host "==> Checking PowerShell syntax" -ForegroundColor Cyan
    Assert-ScriptSyntax $BootScript
    Assert-ScriptSyntax $MyInvocation.MyCommand.Path

    $expectedKernelSha = (Get-FileHash -LiteralPath $ResolvedKernel -Algorithm SHA256).Hash.ToLowerInvariant()
    $expectedRootSha   = (Get-FileHash -LiteralPath $ResolvedRoot   -Algorithm SHA256).Hash.ToLowerInvariant()

    Write-Host ""
    Write-Host "==> Positive case 1: candidate -KernelPath with default root" -ForegroundColor Cyan
    $out1 = New-OwnedTempPath "case1-kernel-only.bin"
    $res1 = Invoke-PackOnlyScript @("-KernelPath", $ResolvedKernel, "-SessionSec", "120", "-Cpus", "7", "-PackOnly", $out1)
    if ($res1.ExitCode -ne 0) {
        throw "Case 1 failed (exit $($res1.ExitCode)):`n$($res1.Output)"
    }
    $defaultRootSha = (Get-FileHash -LiteralPath (Resolve-Path -LiteralPath $DefaultRoot).ProviderPath -Algorithm SHA256).Hash.ToLowerInvariant()
    Test-XnupBinary -BinPath $out1 -ExpectedKernelSha $expectedKernelSha -ExpectedRootSha $defaultRootSha -Label "case1-kernel-only"

    Write-Host ""
    Write-Host "==> Positive case 2: explicit -KernelPath and -RootPath" -ForegroundColor Cyan
    $out2 = New-OwnedTempPath "case2-kernel-and-root.bin"
    $res2 = Invoke-PackOnlyScript @("-KernelPath", $ResolvedKernel, "-RootPath", $ResolvedRoot, "-SessionSec", "120", "-Cpus", "7", "-PackOnly", $out2)
    if ($res2.ExitCode -ne 0) {
        throw "Case 2 failed (exit $($res2.ExitCode)):`n$($res2.Output)"
    }
    Test-XnupBinary -BinPath $out2 -ExpectedKernelSha $expectedKernelSha -ExpectedRootSha $expectedRootSha -Label "case2-kernel-and-root"

    Write-Host ""
    Write-Host "==> Negative case 1: .o object file passed as -KernelPath" -ForegroundColor Cyan
    $siblingObj = Join-Path (Split-Path -Parent $ResolvedKernel) "HakiosMetalCA.o"
    if (Test-Path -LiteralPath $siblingObj -PathType Leaf) {
        $objInput = $siblingObj
    } else {
        $objInput = New-OwnedTempPath "synthetic.o"
        $objBytes = New-Object byte[] 64
        # Mach-O 64 magic CF FA ED FE, CPU_TYPE_ARM64 0x0100000C, filetype 1 (MH_OBJECT)
        $objBytes[0] = 0xCF; $objBytes[1] = 0xFA; $objBytes[2] = 0xED; $objBytes[3] = 0xFE
        $objBytes[4] = 0x0C; $objBytes[5] = 0x00; $objBytes[6] = 0x00; $objBytes[7] = 0x01
        $objBytes[12] = 0x01
        [System.IO.File]::WriteAllBytes($objInput, $objBytes)
    }
    $negOut1 = New-OwnedTempPath "neg1-obj.bin"
    $resNeg1 = Invoke-PackOnlyScript @("-KernelPath", $objInput, "-SessionSec", "120", "-Cpus", "7", "-PackOnly", $negOut1)
    if ($resNeg1.ExitCode -eq 0) {
        throw "Negative case 1 unexpectedly succeeded with object file: $objInput"
    }
    if (Test-Path -LiteralPath $negOut1) {
        throw "Negative case 1 unexpectedly created output file: $negOut1"
    }
    Write-Host ("  PASS neg1-object-file rejected (exit={0}, input={1})" -f $resNeg1.ExitCode, (Split-Path -Leaf $objInput)) -ForegroundColor Green

    Write-Host ""
    Write-Host "==> Negative case 2: existing -PackOnly output path must fail and remain unchanged" -ForegroundColor Cyan
    $existingOut = New-OwnedTempPath "neg2-existing.bin"
    $sentinelContent = [System.Text.Encoding]::UTF8.GetBytes("ONYX-D27-EXISTING-FILE-SENTINEL-$RunId")
    [System.IO.File]::WriteAllBytes($existingOut, $sentinelContent)
    $beforeSha = (Get-FileHash -LiteralPath $existingOut -Algorithm SHA256).Hash.ToLowerInvariant()

    $resNeg2 = Invoke-PackOnlyScript @("-KernelPath", $ResolvedKernel, "-SessionSec", "120", "-Cpus", "7", "-PackOnly", $existingOut)
    if ($resNeg2.ExitCode -eq 0) {
        throw "Negative case 2 unexpectedly succeeded on existing output file: $existingOut"
    }
    if (-not (Test-Path -LiteralPath $existingOut -PathType Leaf)) {
        throw "Negative case 2 deleted existing file: $existingOut"
    }
    $afterSha = (Get-FileHash -LiteralPath $existingOut -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($afterSha -ne $beforeSha) {
        throw "Negative case 2 modified existing file! before=$beforeSha after=$afterSha"
    }
    Write-Host ("  PASS neg2-existing-file rejected & unchanged (exit={0}, sha256={1}..)" -f $resNeg2.ExitCode, $afterSha.Substring(0, 12)) -ForegroundColor Green

    Write-Host ""
    Write-Host "ALL PACK-ONLY TESTS PASSED." -ForegroundColor Green
} finally {
    foreach ($tmp in $OwnedTempFiles) {
        $fullTmp = [System.IO.Path]::GetFullPath($tmp)
        $leaf    = Split-Path -Leaf $fullTmp
        if ($fullTmp.StartsWith($TempRoot, [System.StringComparison]::OrdinalIgnoreCase) -and
            $leaf.StartsWith($RunPrefix, [System.StringComparison]::OrdinalIgnoreCase) -and
            (Test-Path -LiteralPath $fullTmp -PathType Leaf)) {
            Remove-Item -LiteralPath $fullTmp -Force -ErrorAction SilentlyContinue
        }
    }
}
