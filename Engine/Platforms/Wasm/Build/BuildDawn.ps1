<#
.SYNOPSIS
  Rebuild the Wasm kit's Dawn pieces: webgpu_dawn.dll/.lib and tint.exe for Win64, and the emdawnwebgpu
  package for the web, from Dawn chromium/8059 (42d0e90fe355) with the Tint patches in Build/ThirdPartySource/dawn-tint-*.patch.
  Every machine path is a parameter.

.DESCRIPTION
  Stages (each is one call; Configure and ConfigureWasm fetch Dawn's third-party dependencies over the network, so they need
  the network):
    Patch          git am the Tint patches onto a clean chromium/8059 checkout in -DawnRoot
    Configure      CMake/Ninja configure of the native build (out/win-rel): D3D12 only, monolithic shared library, Tint cmd
    PatchDeps      git am the dependency patches (Build/ThirdPartySource/dawn-spirv-tools-*.patch) inside the fetched
                   third_party/spirv-tools/src. After every Configure: its dependency fetch checks each dependency out at
                   its DEPS revision, which undoes them (Build refuses a checkout without them)
    Build          build webgpu_dawn, tint_cmd_tint_cmd (and the HelloTriangle sample)
    ConfigureWasm  emcmake configure of the wasm build (out/wasm) with -Emsdk
    BuildWasm      build the emdawnwebgpu package
    Stage          copy the outputs into Engine/Platforms/Wasm (lib/Win64, Build/ThirdParty/emdawnwebgpu) and print their sha1s
                   for KIT.md and kit-manifest.sha1 (rebuilt binaries will not be byte-identical to the tracked ones: check
                   behaviour with the WGSL sweep)
  The compiler is MSVC from -MsvcRoot (AutoSDK 14.50.35739 by default; 14.51 is banned for this branch) with the Windows SDK
  from -WinSdkRoot; no vcvars is needed. CMake and Ninja come from -CMake and -Ninja (not installed on the build machine as of
  2026-10-31).

  tint-sm5.exe (the desktop tier's Tint, patch 3's --allow-non-uniform-subgroups), reproducibly:
    -Stage Patch; -Stage Configure; -Stage PatchDeps; -Stage Build -Targets tint_cmd_tint_cmd; -Stage Stage -TintName tint-sm5.exe -TintOnly
  Both compilers get prefix maps (MSVC /d1trimfile, clang -ffile-prefix-map): no machine path in the binaries' __FILE__.

  Status: recipe only. Not run yet (it needs Dawn's sources, CMake and Ninja).
  The kit's tint.exe is Tint rev b; tint-sm5.exe is the build with patch 3.

.EXAMPLE
  powershell -File Engine/Platforms/Wasm/Build/BuildDawn.ps1 -Stage Patch -DawnRoot <Dawn checkout>
#>
param(
    [ValidateSet('Patch', 'Configure', 'PatchDeps', 'Build', 'ConfigureWasm', 'BuildWasm', 'Stage')][string]$Stage = 'Build',
    [Parameter(Mandatory = $true)][string]$DawnRoot,
    [string]$Emsdk = $env:WASM_EMSDK_ROOT,
    [string]$MsvcRoot = $(if ($env:UE_SDKS_ROOT) { Join-Path $env:UE_SDKS_ROOT 'HostWin64\Win64\VS2026\14.50.35739' } else { '' }),
    [string]$WinSdkRoot = $(if ($env:UE_SDKS_ROOT) { Join-Path $env:UE_SDKS_ROOT 'HostWin64\Win64\Windows Kits\10' } else { '' }),
    [string]$WinSdkVersion = '10.0.26100.0',
    [string]$CMake = 'cmake',
    [string]$Ninja = 'ninja',
    [int]$Jobs = 24,
    [string[]]$Targets = @('webgpu_dawn', 'tint_cmd_tint_cmd', 'HelloTriangle'),
    [string]$DawnBase = '42d0e90fe355',
    # UE 5.9: the SPIRV-Tools revision chromium/8059's DEPS pins; PatchDeps applies the dawn-spirv-tools patches onto it
    [string]$SpirvToolsBase = 'd6f63db7031c',
    # UE 5.9: the kit name the built tint.exe is staged as. With all three patches applied (Patch) the build is the
    # desktop tier's Tint: -Stage Stage -TintName tint-sm5.exe -TintOnly. With patches 1-2 only it is the kit's tint.exe
    [ValidateSet('tint.exe', 'tint-sm5.exe')][string]$TintName = 'tint.exe',
    # Stage only the Tint (not webgpu_dawn.dll/.lib or the emdawnwebgpu package)
    [switch]$TintOnly
)
$ErrorActionPreference = 'Stop'
$Wasm = Split-Path -Parent $PSScriptRoot
$Native = Join-Path $DawnRoot 'out\win-rel'
$Wasm = Join-Path $DawnRoot 'out\wasm'

function Set-MsvcEnv {
    if (-not $MsvcRoot -or -not (Test-Path $MsvcRoot)) { throw "MSVC not found at '$MsvcRoot' (pass -MsvcRoot or set UE_SDKS_ROOT)" }
    if ($MsvcRoot -match '14\.51') { throw "MSVC 14.51 is banned for this branch: $MsvcRoot" }
    $inc = Join-Path $WinSdkRoot "Include\$WinSdkVersion"
    $lib = Join-Path $WinSdkRoot "Lib\$WinSdkVersion"
    $env:INCLUDE = @((Join-Path $MsvcRoot 'include'), (Join-Path $MsvcRoot 'atlmfc\include'), "$inc\ucrt", "$inc\um", "$inc\shared", "$inc\winrt") -join ';'
    $env:LIB = @((Join-Path $MsvcRoot 'lib\x64'), (Join-Path $MsvcRoot 'atlmfc\lib\x64'), "$lib\ucrt\x64", "$lib\um\x64") -join ';'
    $env:PATH = @((Join-Path $MsvcRoot 'bin\Hostx64\x64'), (Join-Path $WinSdkRoot "bin\$WinSdkVersion\x64"), $env:PATH) -join ';'
}

function Set-EmsdkEnv {
    if (-not $Emsdk -or -not (Test-Path (Join-Path $Emsdk '.emscripten'))) { throw "emsdk not found at '$Emsdk' (pass -Emsdk or set WASM_EMSDK_ROOT)" }
    $env:EMSDK = $Emsdk
    $env:EM_CONFIG = Join-Path $Emsdk '.emscripten'
    $node = (Get-ChildItem (Join-Path $Emsdk 'node') -Directory | Select-Object -First 1).FullName
    $py = (Get-ChildItem (Join-Path $Emsdk 'python') -Directory | Select-Object -First 1).FullName
    $env:PATH = @((Join-Path $Emsdk 'upstream\emscripten'), (Join-Path $Emsdk 'upstream\bin'), "$node\bin", $node, $py, $env:PATH) -join ';'
}

# UE 5.9: MSVC trims the checkout's root from __FILE__ (/d1trimfile, a prefix with its trailing separator)
function Get-TrimFlag {
    $root = (Resolve-Path $DawnRoot).Path.TrimEnd('\', '/') + '\'
    return "/d1trimfile:$root"
}

# UE 5.9: clang (emscripten) maps the checkout and the emsdk to fixed names, both slash forms
function Get-PrefixMapFlags {
    $maps = @()
    foreach ($pair in @(@((Resolve-Path $DawnRoot).Path, 'dawn'), @($Emsdk, '/emsdk'))) {
        $native = $pair[0].TrimEnd('\', '/')
        foreach ($from in @($native, $native.Replace('\', '/')) | Select-Object -Unique) { $maps += "-ffile-prefix-map=$from=$($pair[1])" }
    }
    return $maps -join ' '
}

function Invoke-Checked([string]$Exe, [string[]]$ArgList) {
    & $Exe @ArgList
    if ($LASTEXITCODE -ne 0) { throw "failed ($LASTEXITCODE): $Exe $($ArgList -join ' ')" }
}

# UE 5.9: the SPIRV-Tools patches, and a check that the fetched checkout carries them ($SpirvToolsBase plus exactly those commits)
function Get-SpirvToolsPatches {
    return @(Get-ChildItem (Join-Path $PSScriptRoot 'ThirdPartySource') -Filter 'dawn-spirv-tools-*.patch' | Sort-Object Name)
}

function Assert-SpirvToolsPatched([string]$When) {
    $patches = Get-SpirvToolsPatches
    if ($patches.Count -eq 0) { return }
    $src = Join-Path $DawnRoot 'third_party\spirv-tools\src'
    $count = & git -C $src rev-list --count "$SpirvToolsBase..HEAD"
    if ($LASTEXITCODE -ne 0 -or [int]$count -ne $patches.Count) {
        throw "SPIRV-Tools in $src does not carry the $($patches.Count) dawn-spirv-tools patch(es) $When; run -Stage PatchDeps after Configure (Configure's dependency fetch undoes them)"
    }
}

switch ($Stage) {
    'Patch' {
        $head = (& git -C $DawnRoot rev-parse HEAD).Trim()
        if (-not $head.StartsWith($DawnBase)) { throw "Dawn checkout $DawnRoot is at $head, expected $DawnBase (chromium/8059)" }
        $patches = Get-ChildItem (Join-Path $PSScriptRoot 'ThirdPartySource') -Filter 'dawn-tint-*.patch' | Sort-Object Name
        Invoke-Checked 'git' (@('-C', $DawnRoot, 'am') + ($patches | ForEach-Object { $_.FullName }))
    }
    'Configure' {
        Set-MsvcEnv
        Invoke-Checked $CMake @('-S', $DawnRoot, '-B', $Native, '-G', 'Ninja', "-DCMAKE_MAKE_PROGRAM=$Ninja", '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_C_COMPILER=cl', '-DCMAKE_CXX_COMPILER=cl', '-DDAWN_FETCH_DEPENDENCIES=ON',
            '-DDAWN_BUILD_MONOLITHIC_LIBRARY=SHARED', '-DDAWN_ENABLE_D3D12=ON', '-DDAWN_ENABLE_VULKAN=OFF', '-DDAWN_ENABLE_D3D11=OFF',
            '-DDAWN_ENABLE_OPENGLES=OFF', '-DDAWN_ENABLE_DESKTOP_GL=OFF', '-DTINT_BUILD_SPV_READER=ON', '-DTINT_BUILD_WGSL_WRITER=ON',
            '-DTINT_BUILD_CMD_TOOLS=ON', '-DDAWN_BUILD_SAMPLES=ON', '-DTINT_BUILD_TESTS=OFF', '-DDAWN_BUILD_TESTS=OFF',
            '-DDAWN_BUILD_PROTOBUF=OFF',
            # UE 5.9: __FILE__ relative to the checkout. Tint's ICE messages quote it and ShaderFormatWGSL cooks them into
            # stub shaders (the release scan found absolute Dawn/Tint source paths in shader libraries; the tracked tint.exe
            # and tint-sm5.exe hold their build machines' absolute paths). _INIT keeps CMake's own MSVC defaults
            "-DCMAKE_C_FLAGS_INIT=$(Get-TrimFlag)", "-DCMAKE_CXX_FLAGS_INIT=$(Get-TrimFlag)",
            # UE 5.9: an 8 MB stack reserve. Tint recurses per nesting level, and MSVC's frames overflow the default 1 MB on
            # deeply nested shaders (RenderSkyAtmosphereEditorHudPS/0: 418 selection merges, 0xC00000FD)
            '-DCMAKE_EXE_LINKER_FLAGS_INIT=/STACK:8388608')
    }
    'PatchDeps' {
        # UE 5.9: after Configure, whose dependency fetch (tools/fetch_dawn_dependencies.py) checks every dependency out at
        # its DEPS revision and so undoes these
        $src = Join-Path $DawnRoot 'third_party\spirv-tools\src'
        $head = (& git -C $src rev-parse HEAD).Trim()
        if (-not $head.StartsWith($SpirvToolsBase)) { throw "SPIRV-Tools checkout $src is at $head, expected $SpirvToolsBase (run Configure first)" }
        $patches = Get-SpirvToolsPatches
        if ($patches.Count -gt 0) { Invoke-Checked 'git' (@('-C', $src, 'am') + ($patches | ForEach-Object { $_.FullName })) }
    }
    'Build' {
        Set-MsvcEnv
        Assert-SpirvToolsPatched 'before the build'
        Invoke-Checked $CMake (@('--build', $Native, '-j', "$Jobs", '--target') + $Targets)
        # A CMake re-run inside the build (a CMake file changed) fetches the dependencies again
        Assert-SpirvToolsPatched 'after the build (CMake re-ran and fetched the dependencies: run PatchDeps, then Build again)'
    }
    'ConfigureWasm' {
        Set-EmsdkEnv
        Invoke-Checked 'emcmake.bat' @($CMake, '-S', $DawnRoot, '-B', $Wasm, '-G', 'Ninja', "-DCMAKE_MAKE_PROGRAM=$Ninja",
            '-DCMAKE_BUILD_TYPE=Release', '-DDAWN_FETCH_DEPENDENCIES=ON', '-DDAWN_BUILD_PROTOBUF=OFF', '-DTINT_BUILD_TESTS=OFF',
            '-DDAWN_BUILD_TESTS=OFF',
            # UE 5.9: no machine paths (Release already defines NDEBUG)
            "-DCMAKE_C_FLAGS_INIT=$(Get-PrefixMapFlags)", "-DCMAKE_CXX_FLAGS_INIT=$(Get-PrefixMapFlags)")
    }
    'BuildWasm' {
        Set-EmsdkEnv
        # chromium/8059: the package copies the C++ module interface before anything generates it, so build that first
        Invoke-Checked $CMake @('--build', $Wasm, '-j', "$Jobs", '--target', 'dawncpp_module')
        Invoke-Checked $CMake @('--build', $Wasm, '-j', "$Jobs", '--target', 'emdawnwebgpu_pkg')
    }
    'Stage' {
        $lib = Join-Path $Wasm 'Source\ThirdParty\WebGPU\lib\Win64'
        Copy-Item (Join-Path $Native 'tint.exe') (Join-Path $lib $TintName) -Force
        $dst = Join-Path $Wasm 'Build\ThirdParty\emdawnwebgpu'
        if (-not $TintOnly) {
            foreach ($f in @('webgpu_dawn.dll', 'webgpu_dawn.lib')) {
                Copy-Item (Join-Path $Native $f) (Join-Path $lib $f) -Force
            }
            $pkg = Join-Path $Wasm 'emdawnwebgpu_pkg'
            if (Test-Path $pkg) {
                # UE 5.9: the kit's emdawnwebgpu.port.py carries a UE change (it links the kit archive); keep it, then
                # rebuild that archive from the new webgpu.cpp: python Build/BuildThirdParty.py --arch wasm64 emdawnwebgpu
                $port = Join-Path $dst 'emdawnwebgpu.port.py'
                $kept = if (Test-Path $port) { [System.IO.File]::ReadAllBytes($port) } else { $null }
                Copy-Item (Join-Path $pkg '*') $dst -Recurse -Force
                if ($kept) {
                    [System.IO.File]::WriteAllBytes($port, $kept)
                    Write-Host "kept the kit's emdawnwebgpu.port.py; merge the package's by hand if it changed, then run BuildThirdParty.py emdawnwebgpu"
                }
            }
        }
        if (-not (Test-Path $dst)) { $dst = $lib }
        Get-ChildItem $lib, $dst -File -Recurse | Where-Object { $_.Name -ne '.gitignore' } |
            ForEach-Object { '{0} *{1}' -f (Get-FileHash $_.FullName -Algorithm SHA1).Hash.ToLower(), $_.FullName.Substring($Wasm.Length + 1).Replace('\', '/') }
    }
}
