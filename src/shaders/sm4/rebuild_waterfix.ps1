<#
    Rebuilds / verifies the patched reversed-Z water pixel shader blobs in
    src\features\release\display\d3d10_waterfix_data.inc from the engine's
    dumped shaders ps_48E4EA97.bin (translucent additive reflection water)
    and ps_7FBA0D9A.bin (opaque water).

    Both engine pixel shaders compute their ripple distance fade from the
    vertex clip-position varying's .z component:
        mul_sat r0.w, v6.z (or v3.z), l(0.000500)
    Reversed-Z clip.z makes that fade collapse, so the ripples keep their
    full high-frequency normal detail. The patch converts the varying to a
    w - z distance first:
        dcl_temps N -> N + 1
        add rN, vX.w, -vX.z
        mul_sat r0.w, rN.w, l(0.000500)
    The stock shaders stay active in the standard-depth water-reflection
    capture view; the embedded patched blobs are only bound in the main view.

    The engine's shader dumps are not redistributed in this repository.
    Dump them with EE_SM4_DUMP=<dir> (see d3d10_visuals.inc), which writes
    ps_48E4EA97.bin and ps_7FBA0D9A.bin, then run:
        powershell -ExecutionPolicy Bypass -File src\shaders\sm4\rebuild_waterfix.ps1 -DumpDir <dir>

    With -Check the embedded blobs are validated structurally; when -DumpDir
    is also given they are re-derived from the original dumps and compared
    byte-for-byte.
#>
[CmdletBinding()]
param(
    [string]$DumpDir = '',
    [switch]$Check
)

$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$incPath = Join-Path $repoRoot 'src\features\release\display\d3d10_waterfix_data.inc'

$specs = @(
    @{
        Array      = 'kD3D10WaterTransRevPS'
        File       = 'ps_48E4EA97.bin'
        Hash       = [uint32]0x48E4EA97
        OrigLength = 5872
        Length     = 5904
        InputReg   = 6
        TempReg    = 5
        Checksum   = [byte[]](0x12, 0x98, 0x23, 0xE8, 0x2B, 0x3D, 0xF9, 0x92,
                              0x1E, 0x76, 0x7D, 0x1F, 0x5F, 0x1B, 0xF0, 0x0F)
    },
    @{
        Array      = 'kD3D10WaterOpaqueRevPS'
        File       = 'ps_7FBA0D9A.bin'
        Hash       = [uint32]0x7FBA0D9A
        OrigLength = 6216
        Length     = 6248
        InputReg   = 3
        TempReg    = 6
        Checksum   = [byte[]](0xEF, 0xFC, 0xAF, 0xFB, 0x55, 0xA5, 0x46, 0x4A,
                              0x1D, 0x22, 0x9D, 0x34, 0x42, 0x22, 0x84, 0x4D)
    }
)

function Read-U32([byte[]]$bytes, [int]$offset) {
    return [System.BitConverter]::ToUInt32($bytes, $offset)
}

function Write-U32([byte[]]$bytes, [int]$offset, [uint32]$value) {
    $b = [System.BitConverter]::GetBytes($value)
    [Array]::Copy($b, 0, $bytes, $offset, 4)
}

function Get-Fnv1a32([byte[]]$bytes) {
    [uint64]$hash = 2166136261
    for ($i = 0; $i -lt $bytes.Length; $i++) {
        $hash = $hash -bxor [uint64]$bytes[$i]
        $hash = ($hash * 16777619) % 4294967296
    }
    return [uint32]$hash
}

function Find-PatternOnce([byte[]]$bytes, [byte[]]$pattern, [string]$label) {
    $found = -1
    for ($i = 0; $i -le ($bytes.Length - $pattern.Length); $i++) {
        $ok = $true
        for ($j = 0; $j -lt $pattern.Length; $j++) {
            if ($bytes[$i + $j] -ne $pattern[$j]) { $ok = $false; break }
        }
        if ($ok) {
            if ($found -ge 0) { throw "$label pattern occurs more than once" }
            $found = $i
        }
    }
    if ($found -lt 0) { throw "$label pattern not found" }
    return $found
}

function Get-DxbcChunks([byte[]]$bytes) {
    if ($bytes.Length -lt 32 -or
        [System.Text.Encoding]::ASCII.GetString($bytes, 0, 4) -ne 'DXBC') {
        throw 'not a DXBC container'
    }
    $count = Read-U32 $bytes 28
    $chunks = @()
    for ($i = 0; $i -lt $count; $i++) {
        $off = Read-U32 $bytes (32 + 4 * $i)
        if ($off + 8 -gt $bytes.Length) { throw 'DXBC chunk offset out of range' }
        $size = Read-U32 $bytes ($off + 4)
        if ($off + 8 + $size -gt $bytes.Length) { throw 'DXBC chunk size out of range' }
        $chunks += ,@{ Name = [System.Text.Encoding]::ASCII.GetString($bytes, $off, 4); Offset = [int]$off; Size = [int]$size }
    }
    return $chunks
}

function Get-ShdrOffset([byte[]]$bytes) {
    foreach ($c in (Get-DxbcChunks $bytes)) {
        if ($c.Name -eq 'SHDR') { return $c.Offset }
    }
    throw 'SHDR chunk not found'
}

function Get-InsertInstruction([int]$inputReg, [int]$tempReg) {
    $ins = New-Object byte[] 32
    $head = [byte[]](0x00, 0x00, 0x00, 0x08, 0x82, 0x00, 0x10, 0x00)
    [Array]::Copy($head, 0, $ins, 0, 8)
    [Array]::Copy([System.BitConverter]::GetBytes([uint32]$tempReg), 0, $ins, 8, 4)
    $mid = [byte[]](0x3A, 0x10, 0x10, 0x00)
    [Array]::Copy($mid, 0, $ins, 12, 4)
    [Array]::Copy([System.BitConverter]::GetBytes([uint32]$inputReg), 0, $ins, 16, 4)
    $neg = [byte[]](0x2A, 0x10, 0x10, 0x80, 0x41, 0x00, 0x00, 0x00)
    [Array]::Copy($neg, 0, $ins, 20, 8)
    [Array]::Copy([System.BitConverter]::GetBytes([uint32]$inputReg), 0, $ins, 28, 4)
    return ,$ins
}

function Get-MulSatPattern([int]$inputReg) {
    $p = New-Object byte[] 28
    $head = [byte[]](0x38, 0x20, 0x00, 0x07, 0x82, 0x00, 0x10, 0x00,
                     0x00, 0x00, 0x00, 0x00, 0x2A, 0x10, 0x10, 0x00)
    [Array]::Copy($head, 0, $p, 0, 16)
    [Array]::Copy([System.BitConverter]::GetBytes([uint32]$inputReg), 0, $p, 16, 4)
    $tail = [byte[]](0x01, 0x40, 0x00, 0x00, 0x6F, 0x12, 0x03, 0x3A)
    [Array]::Copy($tail, 0, $p, 20, 8)
    return ,$p
}

function Get-PatchedMulSatPattern([int]$tempReg) {
    $p = New-Object byte[] 28
    $head = [byte[]](0x38, 0x20, 0x00, 0x07, 0x82, 0x00, 0x10, 0x00,
                     0x00, 0x00, 0x00, 0x00, 0x3A, 0x00, 0x10, 0x00)
    [Array]::Copy($head, 0, $p, 0, 16)
    [Array]::Copy([System.BitConverter]::GetBytes([uint32]$tempReg), 0, $p, 16, 4)
    $tail = [byte[]](0x01, 0x40, 0x00, 0x00, 0x6F, 0x12, 0x03, 0x3A)
    [Array]::Copy($tail, 0, $p, 20, 8)
    return ,$p
}

function Get-DclTempsPattern([int]$count) {
    return ,([byte[]](0x68, 0x00, 0x00, 0x02, [byte]($count -band 0xFF),
                      [byte](($count -shr 8) -band 0xFF),
                      [byte](($count -shr 16) -band 0xFF),
                      [byte](($count -shr 24) -band 0xFF)))
}

function Patch-WaterBlob([byte[]]$orig, [hashtable]$spec) {
    if ($orig.Length -ne $spec.OrigLength) {
        throw "$($spec.File): expected $($spec.OrigLength) bytes, got $($orig.Length)"
    }
    $hash = Get-Fnv1a32 $orig
    if ($hash -ne $spec.Hash) {
        throw ("{0}: FNV-1a hash {1:X8} does not match expected {2:X8}" -f $spec.File, $hash, $spec.Hash)
    }
    $chunks = Get-DxbcChunks $orig
    $shdr = $null
    foreach ($c in $chunks) { if ($c.Name -eq 'SHDR') { $shdr = $c } }
    if (-not $shdr) { throw "$($spec.File): SHDR chunk not found" }
    $dataOff = $shdr.Offset + 8
    $dclRel = Find-PatternOnce $orig (Get-DclTempsPattern $spec.TempReg) 'dcl_temps'
    if ($dclRel -lt $dataOff -or $dclRel + 8 -gt $dataOff + $shdr.Size) {
        throw "$($spec.File): dcl_temps outside SHDR"
    }
    $mulRel = Find-PatternOnce $orig (Get-MulSatPattern $spec.InputReg) 'mul_sat'
    if ($mulRel -lt $dataOff -or $mulRel + 28 -gt $dataOff + $shdr.Size) {
        throw "$($spec.File): mul_sat outside SHDR"
    }
    if ($mulRel -le $dclRel) { throw "$($spec.File): unexpected instruction order" }

    $new = New-Object byte[] ($orig.Length + 32)
    [Array]::Copy($orig, 0, $new, 0, $mulRel)
    [Array]::Copy((Get-InsertInstruction $spec.InputReg $spec.TempReg), 0, $new, $mulRel, 32)
    [Array]::Copy($orig, $mulRel, $new, $mulRel + 32, $orig.Length - $mulRel)

    Write-U32 $new 24 ([uint32]$new.Length)
    $chunkCount = Read-U32 $orig 28
    for ($i = 0; $i -lt $chunkCount; $i++) {
        $oldOff = Read-U32 $orig (32 + 4 * $i)
        if ($oldOff -ge $mulRel) { Write-U32 $new (32 + 4 * $i) ($oldOff + 32) }
    }
    Write-U32 $new ($shdr.Offset + 4) ([uint32]($shdr.Size + 32))
    Write-U32 $new ($dataOff + 4) ([uint32]((Read-U32 $orig ($dataOff + 4)) + 8))
    Write-U32 $new ($dclRel + 4) ([uint32]($spec.TempReg + 1))
    $newMul = $mulRel + 32
    $new[$newMul + 12] = 0x3A; $new[$newMul + 13] = 0x00
    $new[$newMul + 14] = 0x10; $new[$newMul + 15] = 0x00
    Write-U32 $new ($newMul + 16) ([uint32]$spec.TempReg)
    [Array]::Copy($spec.Checksum, 0, $new, 4, 16)
    return ,$new
}

function Test-WaterBlob([byte[]]$bytes, [hashtable]$spec) {
    if ($bytes.Length -ne $spec.Length) { throw "expected $($spec.Length) bytes, got $($bytes.Length)" }
    $chunks = Get-DxbcChunks $bytes
    if ((Read-U32 $bytes 24) -ne $bytes.Length) { throw 'DXBC total size field mismatch' }
    $shdr = $null
    foreach ($c in $chunks) { if ($c.Name -eq 'SHDR') { $shdr = $c } }
    if (-not $shdr) { throw 'SHDR chunk not found' }
    $dataOff = $shdr.Offset + 8
    $insPos = Find-PatternOnce $bytes (Get-InsertInstruction $spec.InputReg $spec.TempReg) 'inserted add'
    $mulPos = Find-PatternOnce $bytes (Get-PatchedMulSatPattern $spec.TempReg) 'patched mul_sat'
    $dclPos = Find-PatternOnce $bytes (Get-DclTempsPattern ($spec.TempReg + 1)) 'patched dcl_temps'
    if ($insPos + 32 -ne $mulPos) { throw 'inserted add is not immediately before mul_sat' }
    if ($dclPos -lt $dataOff -or $dclPos + 8 -gt $dataOff + $shdr.Size) { throw 'dcl_temps outside SHDR' }
    if ($insPos -lt $dataOff -or $mulPos + 28 -gt $dataOff + $shdr.Size) { throw 'mul_sat outside SHDR' }
    if ((Read-U32 $bytes ($dataOff + 4)) -ne ($shdr.Size / 4)) { throw 'SHDR token count mismatch' }
    for ($i = 0; $i -lt 16; $i++) {
        if ($bytes[4 + $i] -ne $spec.Checksum[$i]) { throw 'unexpected DXBC header checksum' }
    }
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

function Get-ArrayText([string]$name, [byte[]]$bytes, [string]$newline) {
    return "static const unsigned char $name[$($bytes.Length)] = {" +
        (Format-Bytes $bytes $newline) + $newline + "};"
}

if ($Check) {
    if (-not (Test-Path $incPath)) { throw "missing $incPath" }
    $incText = [System.IO.File]::ReadAllText($incPath, [System.Text.Encoding]::UTF8)
    foreach ($spec in $specs) {
        $embedded = Get-EmbeddedBytes $incText $spec.Array
        Test-WaterBlob $embedded $spec
        if ($DumpDir) {
            $src = Join-Path $DumpDir $spec.File
            if (-not (Test-Path $src)) { throw "missing source dump: $src" }
            $orig = [System.IO.File]::ReadAllBytes($src)
            $derived = Patch-WaterBlob $orig $spec
            $same = ($derived.Length -eq $embedded.Length)
            if ($same) {
                for ($i = 0; $i -lt $derived.Length; $i++) {
                    if ($derived[$i] -ne $embedded[$i]) { $same = $false; break }
                }
            }
            if (-not $same) { throw "$($spec.Array): embedded blob differs from patched $($spec.File)" }
            Write-Host ('  {0,-34} {1,6:N0} bytes  {2}  match (from {3})' -f $spec.Array, $embedded.Length, ([System.BitConverter]::ToString($spec.Checksum).Replace('-', '')), $spec.File)
        } else {
            Write-Host ('  {0,-34} {1,6:N0} bytes  {2}  match (structural)' -f $spec.Array, $embedded.Length, ([System.BitConverter]::ToString($spec.Checksum).Replace('-', '')))
        }
    }
    exit 0
}

if (-not $DumpDir) {
    throw 'pass -DumpDir <dir with ps_48E4EA97.bin and ps_7FBA0D9A.bin> to rebuild (or -Check)'
}

$patched = @{}
foreach ($spec in $specs) {
    $src = Join-Path $DumpDir $spec.File
    if (-not (Test-Path $src)) { throw "missing source dump: $src" }
    $orig = [System.IO.File]::ReadAllBytes($src)
    $patched[$spec.Array] = Patch-WaterBlob $orig $spec
    Write-Host ('  {0,-34} {1,6:N0} bytes  from {2}' -f $spec.Array, $patched[$spec.Array].Length, $spec.File)
}

$nl = "`r`n"
$header = @"
/* Patched reversed-Z clones of Enslaved's water pixel shaders 48E4EA97
   (translucent additive reflection water) and 7FBA0D9A (opaque water).
   Both read the vertex clip-position TEXCOORD varying's .z component as a
   distance fade for their ripple normals: mul_sat r0.w, v6.z (or v3.z),
   0.0005. Reversed-Z clip.z collapses that fade and exposes the raw
   high-frequency ripple normals.

   Patch (SM4 bytecode): dcl_temps + 1; insert add rT, vX.w, -vX.z before
   the mul_sat (T=5, X=6 for 48E4EA97; T=6, X=3 for 7FBA0D9A) and read rT
   in the mul_sat instead of vX.z. Originals are dumped from the game with
   EE_SM4_DUMP=<dir> (ps_48E4EA97.bin / ps_7FBA0D9A.bin); rebuild with
   src/shaders/sm4/rebuild_waterfix.ps1. The patched blobs are bound only
   in the main reversed view; the standard-depth water-reflection capture
   view keeps the stock shaders. Engine-derived bytecode, no third-party
   code. */
"@
$text = ($header -replace "`r?`n", $nl) + $nl +
    (Get-ArrayText $specs[0].Array $patched[$specs[0].Array] $nl) + $nl + $nl +
    (Get-ArrayText $specs[1].Array $patched[$specs[1].Array] $nl) + $nl
[System.IO.File]::WriteAllText($incPath, $text, (New-Object System.Text.UTF8Encoding($false)))
Write-Host 'wrote d3d10_waterfix_data.inc'
