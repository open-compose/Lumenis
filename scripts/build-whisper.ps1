# Builds whisper.cpp's whisper-cli for the Windows packages and fetches the bundled model (docs/spec/transcripts.md,
# cmake/Whisper.cmake). The folder it fills is what -DLUMENIS_WHISPER_BUNDLE=<folder> installs (as bin\whisper).
#
#   powershell -File scripts\build-whisper.ps1 -OutDir <folder> [-InstallVulkanSdk] [-NoVulkan]
#
# whisper-cli with ggml's backends as DLLs it loads at run time (GGML_BACKEND_DL) beside it: the CPU one for each x64
# instruction set MSVC builds (the best this computer has is chosen) and Vulkan, which runs on the GPU through the
# graphics driver (NVIDIA, AMD and Intel ship one). A computer without a Vulkan driver uses the CPU.
# Building the Vulkan backend needs the Vulkan SDK's headers, import library and glslc (VULKAN_SDK); -InstallVulkanSdk
# installs LunarG's SDK first, as llama.cpp's release workflow does. Nothing of the SDK is shipped.
#
# The model is ggml-base.bin from this repository's whisper-models-1 pre-release, checked against its SHA-256 and the
# SHA-1 whisper.cpp publishes for it (models/README.md). LUMENIS_WHISPER_MODEL_FILE names a copy to use instead.
param(
    [Parameter(Mandatory = $true)][string]$OutDir,
    [switch]$InstallVulkanSdk,
    [switch]$NoVulkan
)
$ErrorActionPreference = 'Stop'

$Version = 'v1.9.6'
$VulkanVersion = '1.4.357.0'
$ModelUrl = 'https://github.com/open-compose/Lumenis/releases/download/whisper-models-1/ggml-base.bin'
$ModelSha256 = '60ed5bc3dd14eea856493d334349b405782ddcaf0028d4b5df4088345fba2efe'
$ModelSha1 = '465707469ff3a37a2b9b8d8f89f2f99de7299dac'

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path
# A short folder on the system drive: MSBuild's file tracking fails past Windows' 260-character paths, which the Vulkan
# shader generator's nested project reaches from the user's temporary folder (CI, 2026-12-05).
$work = Join-Path "$env:SystemDrive\" ("w" + (Get-Random -Maximum 99999))
New-Item -ItemType Directory -Path $work | Out-Null

try {
    if ($InstallVulkanSdk -and -not $NoVulkan -and -not $env:VULKAN_SDK) {
        $installer = Join-Path $work 'VulkanSDK-Installer.exe'
        Invoke-WebRequest -Uri "https://sdk.lunarg.com/sdk/download/$VulkanVersion/windows/vulkansdk-windows-X64-$VulkanVersion.exe" `
            -OutFile $installer
        & $installer --accept-licenses --default-answer --confirm-command install | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "the Vulkan SDK installer failed ($LASTEXITCODE)" }
        $env:VULKAN_SDK = "C:\VulkanSDK\$VulkanVersion"
        $env:PATH = "$env:VULKAN_SDK\Bin;$env:PATH"
    }

    git clone --quiet --depth 1 --branch $Version https://github.com/ggml-org/whisper.cpp "$work\src"
    if ($LASTEXITCODE -ne 0) { throw "cloning whisper.cpp $Version failed" }

    $opts = @('-DCMAKE_BUILD_TYPE=Release', '-DWHISPER_BUILD_TESTS=OFF', '-DWHISPER_BUILD_SERVER=OFF', '-DWHISPER_SDL2=OFF',
              '-DWHISPER_CURL=OFF', '-DGGML_NATIVE=OFF', '-DGGML_OPENMP=OFF', '-DBUILD_SHARED_LIBS=ON',
              '-DGGML_BACKEND_DL=ON', '-DGGML_CPU_ALL_VARIANTS=ON')
    if (-not $NoVulkan -and $env:VULKAN_SDK -and (Test-Path "$env:VULKAN_SDK\Include\vulkan\vulkan.h")) {
        $opts += '-DGGML_VULKAN=ON'
        Write-Host "build-whisper: with Vulkan ($env:VULKAN_SDK)"
    } else {
        Write-Host 'build-whisper: without Vulkan (set VULKAN_SDK or pass -InstallVulkanSdk)'
    }
    cmake -S "$work\src" -B "$work\build" -G 'Visual Studio 17 2022' -A x64 @opts
    if ($LASTEXITCODE -ne 0) { throw 'configuring whisper.cpp failed' }
    # Every target: the backends are DLLs whisper-cli does not depend on.
    cmake --build "$work\build" --config Release --parallel
    if ($LASTEXITCODE -ne 0) { throw 'building whisper.cpp failed' }

    $bin = "$work\build\bin\Release"
    Copy-Item "$bin\whisper-cli.exe" $OutDir
    Get-ChildItem $bin -Filter '*.dll' | Copy-Item -Destination $OutDir

    $model = Join-Path $OutDir 'ggml-base.bin'
    if ($env:LUMENIS_WHISPER_MODEL_FILE) {
        Copy-Item $env:LUMENIS_WHISPER_MODEL_FILE $model
    } else {
        Invoke-WebRequest -Uri $ModelUrl -OutFile $model
    }
    $sha256 = (Get-FileHash -Algorithm SHA256 $model).Hash.ToLower()
    $sha1 = (Get-FileHash -Algorithm SHA1 $model).Hash.ToLower()
    if ($sha256 -ne $ModelSha256 -or $sha1 -ne $ModelSha1) {
        Remove-Item $model
        throw 'ggml-base.bin does not match its checksums'
    }

    # It runs where it is. --help prints to stderr, which Windows PowerShell turns into a terminating error under
    # 'Stop' (CI, 2026-12-05), so only the exit code is checked here.
    $ErrorActionPreference = 'Continue'
    & "$OutDir\whisper-cli.exe" --help *> $null
    $helpExit = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    if ($helpExit -ne 0) { throw "whisper-cli does not run ($helpExit)" }
    Write-Host "build-whisper: $Version in $OutDir"
    Get-ChildItem $OutDir | Format-Table Name, Length
} finally {
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
