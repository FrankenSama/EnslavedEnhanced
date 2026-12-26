param(
    [string]$Fxc = '',
    [switch]$Check
)
$ErrorActionPreference = 'Stop'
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
$inc = $PSScriptRoot
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$out = Join-Path $repoRoot 'build\shadercompile\sm4\out'
New-Item -ItemType Directory -Force -Path $out | Out-Null
function Compile($source, $entry, $chunks, $defines, $destName) {
    $dest = Join-Path $out $destName
    $fxcArgs = @('/nologo','/T','ps_4_0','/E',$entry,'/Gec','/Gfa','/I',$inc,
                 '/D','PIXELSHADER=1','/D','VERTEXSHADER=0','/D','COMPILER_HLSL=1',
                 '/D','SM4_PROFILE=1')
    if ($chunks) { $fxcArgs += @('/D',"NUM_SAMPLE_CHUNKS=$chunks") }
    foreach ($d in $defines) { $fxcArgs += @('/D',$d) }
    $fxcArgs += @('/Fo',$dest,(Join-Path $inc $source))
    # fxc writes harmless warnings (e.g. X3206 implicit truncation) to stderr; keep ErrorActionPreference
    # from turning those into terminating errors and judge success by the exit code instead.
    $previousErrorAction = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $outText = & $Fxc @fxcArgs 2>&1
    $fxcExit = $LASTEXITCODE
    $ErrorActionPreference = $previousErrorAction
    if ($fxcExit -ne 0 -or -not (Test-Path $dest)) { throw "fxc failed for ${destName}: $outText" }
    Write-Host ("{0}  {1} bytes" -f $destName, (Get-Item $dest).Length)
}
Compile 'ShadowProjectionPixelShader_EE.usf' 'Main' 4 @() 'BA08E0D2.bin'
Compile 'ShadowProjectionPixelShader_EE.usf' 'Main' 1 @() '48C10C97.bin'
Compile 'ShadowProjectionPixelShader_EE.usf' 'HardwarePCFMain' 1 @() '10B32784.bin'
Compile 'ModShadowProjectionPixelShader_EE.usf' 'Main' 4 @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1') '3CEB06B8.bin'
Compile 'ModShadowProjectionPixelShader_EE.usf' 'Main' 1 @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1') '6D1A1D7F.bin'
Compile 'ModShadowProjectionPixelShader_EE.usf' 'HardwarePCFMain' 1 @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1') '8D533798.bin'
Compile 'ModShadowProjectionPixelShader_EE.usf' 'Main' 4 @('MODSHADOW_LIGHTTYPE_POINT=1') '5C31AD5C.bin'
Compile 'ModShadowProjectionPixelShader_EE.usf' 'Main' 1 @('MODSHADOW_LIGHTTYPE_POINT=1') '86AB6AEC.bin'
Compile 'ModShadowProjectionPixelShader_EE.usf' 'HardwarePCFMain' 1 @('MODSHADOW_LIGHTTYPE_POINT=1') 'DB5FA4F5.bin'
Compile 'ModShadowProjectionPixelShader_EE.usf' 'Main' 4 @('MODSHADOW_LIGHTTYPE_SPOT=1') 'FF7803A7.bin'
Compile 'ModShadowProjectionPixelShader_EE.usf' 'Main' 1 @('MODSHADOW_LIGHTTYPE_SPOT=1') '5DCF0FDE.bin'
Compile 'ModShadowProjectionPixelShader_EE.usf' 'HardwarePCFMain' 1 @('MODSHADOW_LIGHTTYPE_SPOT=1') 'B0E21FF4.bin'
# branching-PCF shadow permutations (bEnableBranchingPCFShadows=True): 4 light types x 9
# world (BranchingPCFProjectionPixelShader_EE.usf)
Compile 'BranchingPCFProjectionPixelShader_EE.usf' 'Main' '' @('NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=2') '249381E6.bin'
Compile 'BranchingPCFProjectionPixelShader_EE.usf' 'Main' '' @('NUM_REFINING_SAMPLE_CHUNKS=6','NUM_EDGE_SAMPLE_CHUNKS=4') 'B8857A1C.bin'
Compile 'BranchingPCFProjectionPixelShader_EE.usf' 'Main' '' @('NUM_REFINING_SAMPLE_CHUNKS=8','NUM_EDGE_SAMPLE_CHUNKS=4') '98E900DB.bin'
Compile 'BranchingPCFProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('NUM_REFINING_SAMPLE_CHUNKS=1','NUM_EDGE_SAMPLE_CHUNKS=2') '4A264616.bin'
Compile 'BranchingPCFProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('NUM_REFINING_SAMPLE_CHUNKS=2','NUM_EDGE_SAMPLE_CHUNKS=2') 'E2E7A8E5.bin'
Compile 'BranchingPCFProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=4') 'DB504187.bin'
Compile 'BranchingPCFProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('NUM_REFINING_SAMPLE_CHUNKS=1','NUM_EDGE_SAMPLE_CHUNKS=2') 'C2EDD70C.bin'
Compile 'BranchingPCFProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('NUM_REFINING_SAMPLE_CHUNKS=2','NUM_EDGE_SAMPLE_CHUNKS=2') 'FAEA5E11.bin'
Compile 'BranchingPCFProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=4') '1D45ACD0.bin'
# modulative directional
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Main' '' @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1','NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=2') '672ADF7C.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Main' '' @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1','NUM_REFINING_SAMPLE_CHUNKS=6','NUM_EDGE_SAMPLE_CHUNKS=4') 'CE8D6B3C.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Main' '' @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1','NUM_REFINING_SAMPLE_CHUNKS=8','NUM_EDGE_SAMPLE_CHUNKS=4') 'C8D496E8.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1','NUM_REFINING_SAMPLE_CHUNKS=1','NUM_EDGE_SAMPLE_CHUNKS=2') 'EF8CADE3.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1','NUM_REFINING_SAMPLE_CHUNKS=2','NUM_EDGE_SAMPLE_CHUNKS=2') 'C039A4C9.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1','NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=4') 'BB947580.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1','NUM_REFINING_SAMPLE_CHUNKS=1','NUM_EDGE_SAMPLE_CHUNKS=2') '6C82ADDA.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1','NUM_REFINING_SAMPLE_CHUNKS=2','NUM_EDGE_SAMPLE_CHUNKS=2') 'AD5FF62F.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('MODSHADOW_LIGHTTYPE_DIRECTIONAL=1','NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=4') '76FC14C4.bin'
# modulative point
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Main' '' @('MODSHADOW_LIGHTTYPE_POINT=1','NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=2') 'E2A2D415.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Main' '' @('MODSHADOW_LIGHTTYPE_POINT=1','NUM_REFINING_SAMPLE_CHUNKS=6','NUM_EDGE_SAMPLE_CHUNKS=4') '3269C91D.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Main' '' @('MODSHADOW_LIGHTTYPE_POINT=1','NUM_REFINING_SAMPLE_CHUNKS=8','NUM_EDGE_SAMPLE_CHUNKS=4') 'C6FC0E73.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('MODSHADOW_LIGHTTYPE_POINT=1','NUM_REFINING_SAMPLE_CHUNKS=1','NUM_EDGE_SAMPLE_CHUNKS=2') '55471107.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('MODSHADOW_LIGHTTYPE_POINT=1','NUM_REFINING_SAMPLE_CHUNKS=2','NUM_EDGE_SAMPLE_CHUNKS=2') 'F66CEC26.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('MODSHADOW_LIGHTTYPE_POINT=1','NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=4') 'A3373EE7.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('MODSHADOW_LIGHTTYPE_POINT=1','NUM_REFINING_SAMPLE_CHUNKS=1','NUM_EDGE_SAMPLE_CHUNKS=2') '3C0BBC0B.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('MODSHADOW_LIGHTTYPE_POINT=1','NUM_REFINING_SAMPLE_CHUNKS=2','NUM_EDGE_SAMPLE_CHUNKS=2') '1E6FE18E.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('MODSHADOW_LIGHTTYPE_POINT=1','NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=4') '28AC0339.bin'
# modulative spot
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Main' '' @('MODSHADOW_LIGHTTYPE_SPOT=1','NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=2') 'EBC8DBE3.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Main' '' @('MODSHADOW_LIGHTTYPE_SPOT=1','NUM_REFINING_SAMPLE_CHUNKS=6','NUM_EDGE_SAMPLE_CHUNKS=4') '37D49172.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Main' '' @('MODSHADOW_LIGHTTYPE_SPOT=1','NUM_REFINING_SAMPLE_CHUNKS=8','NUM_EDGE_SAMPLE_CHUNKS=4') 'C88C9FFC.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('MODSHADOW_LIGHTTYPE_SPOT=1','NUM_REFINING_SAMPLE_CHUNKS=1','NUM_EDGE_SAMPLE_CHUNKS=2') '830D7EF6.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('MODSHADOW_LIGHTTYPE_SPOT=1','NUM_REFINING_SAMPLE_CHUNKS=2','NUM_EDGE_SAMPLE_CHUNKS=2') '87B6C65C.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'HardwarePCFMain' '' @('MODSHADOW_LIGHTTYPE_SPOT=1','NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=4') 'FD4404BE.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('MODSHADOW_LIGHTTYPE_SPOT=1','NUM_REFINING_SAMPLE_CHUNKS=1','NUM_EDGE_SAMPLE_CHUNKS=2') 'C43B9112.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('MODSHADOW_LIGHTTYPE_SPOT=1','NUM_REFINING_SAMPLE_CHUNKS=2','NUM_EDGE_SAMPLE_CHUNKS=2') '32AE1342.bin'
Compile 'BranchingPCFModProjectionPixelShader_EE.usf' 'Fetch4Main' '' @('MODSHADOW_LIGHTTYPE_SPOT=1','NUM_REFINING_SAMPLE_CHUNKS=3','NUM_EDGE_SAMPLE_CHUNKS=4') '92070D11.bin'
# uber post: 4 NTUberPostProcess permutations + 3 legacy UberPostProcessBlend variants
Compile 'NTUberPostProcess_EE.usf' 'Main' '' @('USING_DOF=0','LENS_GHOSTING=0') '240E4122.bin'
Compile 'NTUberPostProcess_EE.usf' 'Main' '' @('USING_DOF=1','LENS_GHOSTING=0') '9A99F60D.bin'
Compile 'NTUberPostProcess_EE.usf' 'Main' '' @('USING_DOF=1','LENS_GHOSTING=1') '7A00E706.bin'
Compile 'NTUberPostProcess_EE.usf' 'Main' '' @('USING_DOF=0','LENS_GHOSTING=1') '2DC720C1.bin'
Compile 'UberPostProcessBlendPixelShader_EE.usf' 'Main' '' @('REFERENCE_DOF=1','SEPARATE_BLOOM=0') '2456F5EC.bin'
Compile 'UberPostProcessBlendPixelShader_EE.usf' 'Main' '' @('REFERENCE_DOF=0','SEPARATE_BLOOM=1') '132865AA.bin'
Compile 'UberPostProcessBlendPixelShader_EE.usf' 'Main' '' @('REFERENCE_DOF=1','SEPARATE_BLOOM=1') '52B3CDEE.bin'
# family fallback copies of the 4 NTUberPostProcess permutations
$fam = Join-Path $out 'families'
New-Item -ItemType Directory -Force -Path $fam | Out-Null
Copy-Item (Join-Path $out '240E4122.bin') (Join-Path $fam 'uberpost_dof0_ghost0.bin') -Force
Copy-Item (Join-Path $out '2DC720C1.bin') (Join-Path $fam 'uberpost_dof0_ghost1.bin') -Force
Copy-Item (Join-Path $out '9A99F60D.bin') (Join-Path $fam 'uberpost_dof1_ghost0.bin') -Force
Copy-Item (Join-Path $out '7A00E706.bin') (Join-Path $fam 'uberpost_dof1_ghost1.bin') -Force
# bloom gather: NUM_SAMPLES={16,4} x {DOFAndBloom,DOFOnly,BloomOnly}
Compile 'DOFAndBloomGatherPixelShader_EE.usf' 'MainDOFAndBloom' '' @('NUM_SAMPLES=16') '4010CFB0.bin'
Compile 'DOFAndBloomGatherPixelShader_EE.usf' 'MainDOFOnly' '' @('NUM_SAMPLES=16') '317239C8.bin'
Compile 'DOFAndBloomGatherPixelShader_EE.usf' 'MainBloomOnly' '' @('NUM_SAMPLES=16') 'EED4AC5C.bin'
Compile 'DOFAndBloomGatherPixelShader_EE.usf' 'MainDOFAndBloom' '' @('NUM_SAMPLES=4') '9D9A205C.bin'
Compile 'DOFAndBloomGatherPixelShader_EE.usf' 'MainDOFOnly' '' @('NUM_SAMPLES=4') '6F517106.bin'
Compile 'DOFAndBloomGatherPixelShader_EE.usf' 'MainBloomOnly' '' @('NUM_SAMPLES=4') 'F985FE0E.bin'
# motion blur: NUM_SAMPLES=5, MainPixelShader
$dest = Join-Path $out '55D5A193.bin'
& $Fxc /nologo /T ps_4_0 /E MainPixelShader /Gec /Gfa /I $inc /D PIXELSHADER=1 /D VERTEXSHADER=0 /D COMPILER_HLSL=1 /D SM4_PROFILE=1 /D NUM_SAMPLES=5 /Fo $dest (Join-Path $inc 'MotionBlurShader_EE.usf')
if ($LASTEXITCODE -ne 0) { throw 'fxc failed for motion blur' }
Write-Host ("55D5A193.bin  {0} bytes" -f (Get-Item $dest).Length)
# motion blur, dynamic-velocities-only variant (RDEF: t0 VelocityBuffer, t1 SceneColorTexture, no cb2)
$dest = Join-Path $out '6B854481.bin'
& $Fxc /nologo /T ps_4_0 /E MainPixelShaderDynamicVelocitiesOnly /Gec /Gfa /I $inc /D PIXELSHADER=1 /D VERTEXSHADER=0 /D COMPILER_HLSL=1 /D SM4_PROFILE=1 /D NUM_SAMPLES=5 /Fo $dest (Join-Path $inc 'MotionBlurShader_EE.usf')
if ($LASTEXITCODE -ne 0) { throw 'fxc failed for motion blur (dynamic velocities only)' }
Write-Host ("6B854481.bin  {0} bytes" -f (Get-Item $dest).Length)
if ($Check) {
    # Verify every freshly compiled blob against the shipped store without
    # touching shaderinject10\ps or families.
    $ps = Join-Path $repoRoot 'shaderinject10\ps'
    $famStore = Join-Path $repoRoot 'shaderinject10\families'
    $mismatches = 0
    $checked = 0
    foreach ($file in (Get-ChildItem $out -File | Where-Object { $_.Name -match '^[0-9A-Fa-f]{8}\.bin$' })) {
        $shipped = Join-Path $ps $file.Name
        $checked++
        if (-not (Test-Path $shipped)) {
            Write-Host ("MISSING in shaderinject10\ps: {0}" -f $file.Name)
            $mismatches++
            continue
        }
        if ((Get-FileHash $file.FullName -Algorithm SHA256).Hash -ne
            (Get-FileHash $shipped -Algorithm SHA256).Hash) {
            Write-Host ("DIFFERS from shaderinject10\ps: {0}" -f $file.Name)
            $mismatches++
        }
    }
    foreach ($file in (Get-ChildItem $fam -File)) {
        $shipped = Join-Path $famStore $file.Name
        $checked++
        if (-not (Test-Path $shipped) -or
            (Get-FileHash $file.FullName -Algorithm SHA256).Hash -ne
            (Get-FileHash $shipped -Algorithm SHA256).Hash) {
            Write-Host ("MISMATCH in shaderinject10\families: {0}" -f $file.Name)
            $mismatches++
        }
    }
    if ($checked -eq 0 -or $mismatches -gt 0) {
        Write-Error ("shader check FAILED: {0} of {1} blobs differ from shaderinject10" -f $mismatches, $checked)
        exit 1
    }
    Write-Host ("shader check OK: {0} blobs match shaderinject10 byte-for-byte" -f $checked)
    exit 0
}
Write-Host "compiled blobs in $out; run with -Check to verify them against shaderinject10\ps and families"
