<#
    Rebuilds the embedded reversed-Z occlusion-depth pixel shader blob in
    src\features\release\display\d3d10_revdepth_data.inc from
    src\shaders\sm4\ee_downsample_depth_rev.hlsl.

    Requirements: Windows SDK fxc.exe (x86, SM4 profile ps_4_0).

    Usage:
        powershell -ExecutionPolicy Bypass -File src\shaders\sm4\rebuild_revdepth.ps1
        powershell -ExecutionPolicy Bypass -File src\shaders\sm4\rebuild_revdepth.ps1 -Check
        powershell -ExecutionPolicy Bypass -File src\shaders\sm4\rebuild_revdepth.ps1 -Fxc <path\to\fxc.exe>
#>
[CmdletBinding()]
param(
    [string]$Fxc = '',
    [switch]$Check
)

$ErrorActionPreference = 'Stop'

$source = 'ee_downsample_depth_rev.hlsl'
$entry = 'Main'
$arrayName = 'kD3D10ReversedDownsampleDepthPS'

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
$incPath = Join-Path $repoRoot 'src\features\release\display\d3d10_revdepth_data.inc'

Write-Host "fxc        : $Fxc"
Write-Host "shader dir : $PSScriptRoot"
Write-Host "target     : $incPath"

$tempDir = Join-Path ([System.IO.Path]::GetTempPath()) ('ee_revdepth_shader_' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $tempDir | Out-Null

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

try {
    $dest = Join-Path $tempDir 'revdepth.bin'
    $fxcArgs = @(
        '/nologo', '/T', 'ps_4_0', '/E', $entry, '/Gec', '/Gfa',
        '/Fo', $dest, (Join-Path $PSScriptRoot $source)
    )
    $previousErrorAction = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $fxcOutput = & $Fxc @fxcArgs 2>&1
    $fxcExit = $LASTEXITCODE
    $ErrorActionPreference = $previousErrorAction
    if ($fxcExit -ne 0 -or -not (Test-Path $dest)) {
        throw "fxc failed for ${source}: $fxcOutput"
    }

    $bytes = [System.IO.File]::ReadAllBytes($dest)
    $hash = (Get-FileHash $dest -Algorithm SHA256).Hash.Substring(0, 16)

    if ($Check) {
        if (-not (Test-Path $incPath)) { throw "missing $incPath" }
        $incText = [System.IO.File]::ReadAllText($incPath, [System.Text.Encoding]::UTF8)
        $old = Get-EmbeddedBytes $incText $arrayName
        $same = ($old.Length -eq $bytes.Length)
        if ($same) {
            for ($i = 0; $i -lt $old.Length; $i++) {
                if ($old[$i] -ne $bytes[$i]) { $same = $false; break }
            }
        }
        if ($same) {
            Write-Host ('  {0,-34} {1,6:N0} bytes  {2}  match' -f $arrayName, $bytes.Length, $hash)
            exit 0
        }
        Write-Host ('  {0,-34} {1,6:N0} bytes  {2}  DIFFERS from embedded ({3:N0} bytes)' -f $arrayName, $bytes.Length, $hash, $old.Length)
        Write-Host 'embedded reversed-Z depth shader blob is out of date' -ForegroundColor Red
        exit 1
    }

    $nl = "`r`n"
    $header = @"
/* Enslaved Enhanced reversed-Z occlusion-depth pixel shader bytecode.
   Compiled offline with fxc (ps_4_0 /Gec /Gfa) from
   src/shaders/sm4/ee_downsample_depth_rev.hlsl; rebuild with
   src/shaders/sm4/rebuild_revdepth.ps1. Original work, no third-party code. */
"@
    $text = ($header -replace "`r?`n", $nl) + $nl +
        "static const unsigned char $arrayName[$($bytes.Length)] = {" +
        (Format-Bytes $bytes $nl) + $nl + "};" + $nl
    [System.IO.File]::WriteAllText($incPath, $text, (New-Object System.Text.UTF8Encoding($false)))
    Write-Host ('  {0,-34} {1,6:N0} bytes  {2}' -f $arrayName, $bytes.Length, $hash)
    Write-Host 'wrote d3d10_revdepth_data.inc'
} finally {
    Remove-Item $tempDir -Recurse -Force -ErrorAction SilentlyContinue
}
