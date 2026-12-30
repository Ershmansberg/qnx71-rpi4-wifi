param(
    [string]$HostRoot = $(if ($env:QNX710_HOST_ROOT) { $env:QNX710_HOST_ROOT } else { 'C:\qnx710' }),
    [string]$TargetRoot = $(if ($env:QNX710_TARGET_ROOT) { $env:QNX710_TARGET_ROOT } else { 'C:\qnx710\target\qnx7' })
)

$ErrorActionPreference = 'Stop'

$repo = $PSScriptRoot
$src  = Join-Path $repo 'src'
$out  = Join-Path $repo 'out'
$objDir = Join-Path $out 'obj'
$logDir = Join-Path $out 'logs'

$hostBin = Join-Path $HostRoot 'host\win64\x86_64\usr\bin'
if (-not (Test-Path -LiteralPath $hostBin)) { $hostBin = Join-Path $HostRoot 'usr\bin' }
if (-not (Test-Path -LiteralPath $hostBin)) { throw "QNX host tools not found under $HostRoot" }

$gcc = $null
foreach ($cand in 'aarch64-unknown-nto-qnx7.1.0-gcc.exe',
                  'aarch64-unknown-nto-qnx7.0.0-gcc.exe',
                  'ntoaarch64-gcc.exe') {
    $p = Join-Path $hostBin $cand
    if (Test-Path -LiteralPath $p) { $gcc = $p; break }
}
if (-not $gcc) { throw "QNX AArch64 gcc not found in $hostBin" }

if (-not (Test-Path -LiteralPath (Join-Path $TargetRoot 'aarch64le'))) {
    $alt = Join-Path $TargetRoot 'target\qnx7'
    if (Test-Path -LiteralPath (Join-Path $alt 'aarch64le')) { $TargetRoot = $alt }
    else { throw "QNX 7.1 target root not found: $TargetRoot" }
}
$T = Join-Path $TargetRoot 'aarch64le'
$inc = Join-Path $TargetRoot 'usr\include'
foreach ($p in $T, $inc) {
    if (-not (Test-Path -LiteralPath $p)) { throw "QNX 7.1 target path not found: $p" }
}
if (-not (Test-Path -LiteralPath (Join-Path $T 'usr\lib\libnetdrvrS.a')) -and
    -not (Test-Path -LiteralPath (Join-Path $T 'lib\libnetdrvrS.a'))) {
    throw "QNX 7.1 io-pkt libraries not found under $T"
}

$env:QNX_HOST   = (Split-Path -Parent (Split-Path -Parent $hostBin)) -replace '\\', '/'
$env:QNX_TARGET = ($TargetRoot -replace '\\', '/')
$env:PATH       = "$hostBin;$env:PATH"
New-Item -ItemType Directory -Force -Path $out, $objDir, $logDir | Out-Null

function Run-Gcc {
    param([string[]]$Arguments, [string]$Label)
    $outLog = Join-Path $logDir ($Label + '.out.txt')
    $errLog = Join-Path $logDir ($Label + '.err.txt')
    $p = Start-Process -FilePath $gcc -ArgumentList $Arguments -NoNewWindow -Wait -PassThru `
        -RedirectStandardOutput $outLog -RedirectStandardError $errLog
    if ($p.ExitCode -ne 0) {
        if (Test-Path -LiteralPath $outLog) { Get-Content -LiteralPath $outLog -Tail 30 | Write-Host }
        if (Test-Path -LiteralPath $errLog) { Get-Content -LiteralPath $errLog -Tail 40 | Write-Host }
        throw "$Label failed (rc=$($p.ExitCode))"
    }
}

$common = @('-std=gnu99', '-O2', '-D_QNX_SOURCE', '-isystem', $inc, '-I', $src,
    '-L', (Join-Path $T 'lib'), '-L', (Join-Path $T 'usr\lib'),
    '-static-libgcc', '-Wl,-dynamic-linker,/usr/lib/ldqnx-64.so.2')
Run-Gcc ($common + @((Join-Path $src 'sdhc.c'), (Join-Path $src 'wifi-probe.c'),
    '-o', (Join-Path $out 'wifi-probe'))) 'wifi-probe'
Run-Gcc ($common + @((Join-Path $src 'sdhc.c'), (Join-Path $src 'bwfm_chip.c'),
    (Join-Path $src 'wifi-fwload.c'), '-o', (Join-Path $out 'wifi-fwload'))) 'wifi-fwload'
Run-Gcc ($common + @((Join-Path $src 'dhcp-pkt.c'), '-lsocket',
    '-o', (Join-Path $out 'dhcp-pkt'))) 'dhcp-pkt'

$cflags = @('-c', '-fPIC', '-O2', '-std=gnu99', '-D_QNX_SOURCE', '-D_KERNEL', '-DALTQ',
    '-fno-builtin-log', '-I', $src, '-I', (Join-Path $src 'bwfm'),
    '-I', (Join-Path $inc 'io-pkt'), '-I', (Join-Path $inc 'io-pkt\sys-nto'),
    '-isystem', $inc)
$objs = @()
foreach ($pair in @(
    @('sdhc.c', 'sdhc.o'),
    @('bwfm\if_bwfm_qnx.c', 'if_bwfm_qnx.o'),
    @('bwfm\bwfm.c', 'bwfm.o'),
    @('bwfm\bwfm_qnx.c', 'bwfm_qnx.o'))) {
    $of = Join-Path $objDir $pair[1]
    Run-Gcc ($cflags + @((Join-Path $src $pair[0]), '-o', $of)) $pair[1]
    $objs += $of
}

$soOut = Join-Path $out 'devnp-bwfm.so'
Run-Gcc (@('-shared', '-Wl,-h,devnp-bwfm.so', '-Wl,--allow-shlib-undefined', '-static-libgcc',
    '-L', (Join-Path $T 'usr\lib'), '-L', (Join-Path $T 'lib')) + $objs +
    @('-lnetdrvrS', '-ldrvrS', '-lcacheS', '-lm', '-o', $soOut)) 'devnp-bwfm-link'

foreach ($leaf in 'devnp-bwfm.so', 'wifi-probe', 'wifi-fwload', 'dhcp-pkt') {
    $f = Join-Path $out $leaf
    $info = Get-Item -LiteralPath $f
    $hash = (Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash
    Write-Host ("{0}: {1:N0} bytes  SHA256 {2}" -f $leaf, $info.Length, $hash)
}
Write-Host 'BUILD OK'
