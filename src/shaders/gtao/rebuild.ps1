<#
    Rebuilds the embedded D3D10 GTAO pixel shader blobs in
    src\features\release\display\d3d10_gtao_data.inc from the HLSL sources in
    this folder.

    Requirements: Windows SDK fxc.exe (x86, SM4 profile ps_4_0).

    Usage:
        powershell -ExecutionPolicy Bypass -File src\shaders\gtao\rebuild.ps1
        powershell -ExecutionPolicy Bypass -File src\shaders\gtao\rebuild.ps1 -Check
        powershell -ExecutionPolicy Bypass -File src\shaders\gtao\rebuild.ps1 -Fxc <path\to\fxc.exe>

    -Check compiles to a temp folder and compares against the checked-in arrays
    without touching d3d10_gtao_data.inc; exit code 1 means they differ.
#>
[CmdletBinding()]
param(
    [string]$Fxc = '',
    [switch]$Check
)

$ErrorActionPreference = 'Stop'

$shaders = @(
    @{ Source = 'ee_gtao_mask.hlsl';          Entry = 'MaskMain';    Array = 'kD3D10GTAOMaskPS' },
    @{ Source = 'ee_gtao_blur.hlsl';          Entry = 'BlurMain';    Array = 'kD3D10GTAOBlurPS' },
    @{ Source = 'ee_gtao_apply.hlsl';         Entry = 'ApplyMain';   Array = 'kD3D10GTAOApplyPS' },
    @{ Source = 'ee_gtao_temporal.hlsl';      Entry = 'TemporalMain'; Array = 'kD3D10GTAOTemporalPS' },
    @{ Source = 'ee_gtao_depth_resolve.hlsl'; Entry = 'ResolveMain'; Array = 'kD3D10GTAODepthResolve2PS'; Defs = @('/DSAMPLE_COUNT=2') },
    @{ Source = 'ee_gtao_depth_resolve.hlsl'; Entry = 'ResolveMain'; Array = 'kD3D10GTAODepthResolve4PS'; Defs = @('/DSAMPLE_COUNT=4') },
    @{ Source = 'ee_gtao_depth_resolve.hlsl'; Entry = 'ResolveMain'; Array = 'kD3D10GTAODepthResolve8PS'; Defs = @('/DSAMPLE_COUNT=8') }
)

function Find-Fxc {
    $candidates = @()
    $roots = @(
        [Environment]::GetEnvironmentVariable('ProgramFiles(x86)'),
        [Environment]::GetEnvironmentVariable('ProgramFiles')
    )
    foreach ($root in $roots) {
        if (-not $root) { continue }
        $bin = Join-Path $root 'Windows Kits\10\bin'
        if (-not (Test-Path $bin)) { continue }
        foreach ($version in (Get-ChildItem $bin -Directory | Sort-Object Name -Descending)) {
            $candidate = Join-Path $version.FullName 'x86\fxc.exe'
            if (Test-Path $candidate) { $candidates += $candidate }
        }
    }
    $onPath = Get-Command fxc.exe -ErrorAction SilentlyContinue
    if ($onPath) { $candidates += $onPath.Source }
    return ($candidates | Select-Object -First 1)
}

if (-not $Fxc) {
    $Fxc = Find-Fxc
    if (-not $Fxc) {
        Write-Error 'fxc.exe not found; install the Windows SDK or pass -Fxc <path>'
    }
}
if (-not (Test-Path $Fxc)) {
    Write-Error "fxc not found: $Fxc"
}

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$incPath = Join-Path $repoRoot 'src\features\release\display\d3d10_gtao_data.inc'
if (-not (Test-Path $incPath)) {
    Write-Error "missing $incPath"
}

Write-Host "fxc        : $Fxc"
Write-Host "shader dir : $PSScriptRoot"
Write-Host "target     : $incPath"

$tempDir = Join-Path ([System.IO.Path]::GetTempPath()) ('ee_gtao_shaders_' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $tempDir | Out-Null

$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$incText = [System.IO.File]::ReadAllText($incPath, [System.Text.Encoding]::UTF8)
$mismatch = $false
$nl = if ($incText.Contains("`r`n")) { "`r`n" } else { "`n" }

function Get-EmbeddedBytes([string]$text, [string]$name) {
    $pattern = '(?s)static const unsigned char ' + [regex]::Escape($name) + '\[\d+\] = \{(.*?)\r?\n\};'
    $m = [regex]::Match($text, $pattern)
    if (-not $m.Success) { throw "array $name not found in $incPath" }
    $hex = [regex]::Matches($m.Groups[1].Value, '0x([0-9A-Fa-f]{2})')
    $bytes = New-Object byte[] $hex.Count
    for ($i = 0; $i -lt $hex.Count; $i++) {
        $bytes[$i] = [Convert]::ToByte($hex[$i].Groups[1].Value, 16)
    }
    return ,$bytes
}

function Format-Bytes([byte[]]$bytes, [string]$newline) {
    $lines = New-Object System.Collections.Generic.List[string]
    for ($i = 0; $i -lt $bytes.Length; $i += 16) {
        $end = [Math]::Min($i + 16, $bytes.Length)
        $parts = New-Object System.Collections.Generic.List[string]
        for ($j = $i; $j -lt $end; $j++) {
            $parts.Add(('0x{0:X2}' -f $bytes[$j]))
        }
        $lines.Add('    ' + ($parts -join ', '))
    }
    return $newline + ($lines -join (',' + $newline))
}

try {
    foreach ($s in $shaders) {
        $dest = Join-Path $tempDir ($s.Array + '.bin')
        $fxcArgs = @(
            '/nologo', '/T', 'ps_4_0', '/E', $s.Entry, '/Gec', '/Gfa',
            '/I', $PSScriptRoot, '/Fo', $dest
        )
        if ($s.ContainsKey('Defs')) { $fxcArgs += $s.Defs }
        $fxcArgs += (Join-Path $PSScriptRoot $s.Source)
        $previousErrorAction = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        $fxcOutput = & $Fxc @fxcArgs 2>&1
        $fxcExit = $LASTEXITCODE
        $ErrorActionPreference = $previousErrorAction
        if ($fxcExit -ne 0 -or -not (Test-Path $dest)) {
            throw "fxc failed for $($s.Source): $fxcOutput"
        }

        $bytes = [System.IO.File]::ReadAllBytes($dest)
        $hash = (Get-FileHash $dest -Algorithm SHA256).Hash.Substring(0, 16)

        if ($Check) {
            $old = Get-EmbeddedBytes $incText $s.Array
            $same = ($old.Length -eq $bytes.Length)
            if ($same) {
                for ($i = 0; $i -lt $old.Length; $i++) {
                    if ($old[$i] -ne $bytes[$i]) { $same = $false; break }
                }
            }
            if ($same) {
                Write-Host ('  {0,-22} {1,6:N0} bytes  {2}  match' -f $s.Array, $bytes.Length, $hash)
            } else {
                Write-Host ('  {0,-22} {1,6:N0} bytes  {2}  DIFFERS from embedded ({3:N0} bytes)' -f $s.Array, $bytes.Length, $hash, $old.Length)
                $mismatch = $true
            }
        } else {
            $pattern = '(?s)(static const unsigned char ' + [regex]::Escape($s.Array) + '\[)\d+(\] = \{)(.*?)(\r?\n\};)'
            $m = [regex]::Match($incText, $pattern)
            if (-not $m.Success) { throw "array $($s.Array) not found in $incPath" }
            $body = Format-Bytes $bytes $nl
            $incText = $incText.Substring(0, $m.Index) + $m.Groups[1].Value + $bytes.Length +
                $m.Groups[2].Value + $body + $m.Groups[4].Value + $incText.Substring($m.Index + $m.Length)
            Write-Host ('  {0,-22} {1,6:N0} bytes  {2}' -f $s.Array, $bytes.Length, $hash)
        }
    }
} finally {
    Remove-Item $tempDir -Recurse -Force -ErrorAction SilentlyContinue
}

if ($Check) {
    if ($mismatch) {
        Write-Host 'embedded GTAO shader blobs are out of date' -ForegroundColor Red
        exit 1
    }
    Write-Host 'embedded GTAO shader blobs match the HLSL sources'
    exit 0
}

[System.IO.File]::WriteAllText($incPath, $incText, $utf8NoBom)
Write-Host 'wrote d3d10_gtao_data.inc'
