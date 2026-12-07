# Builds the speaker diarization engine for the Windows packages (ROADMAP Phase 14; docs/spec/diarization.md,
# cmake/Diarization.cmake): sherpa-onnx's DLLs, our lumenis-diarize on its C API (tools\diarize), ONNX Runtime and the
# two models, all in one folder, which -DLUMENIS_DIARIZATION_BUNDLE=<folder> installs (as bin\diarization).
#
#   powershell -File scripts\build-diarization.ps1 -OutDir <folder>
#
# The same pieces, versions and checks as scripts/build-diarization.sh, which says where each comes from: ONNX Runtime
# from Microsoft's NuGet package, sherpa-onnx at a pinned tag with only its C API and speaker diarization, the models
# from sherpa-onnx's model releases, each checked against its SHA-256, and the licences into <folder>\licenses.
# LUMENIS_ONNXRUNTIME_NUPKG, LUMENIS_DIARIZATION_MODELS and LUMENIS_SHERPA_CMAKE_ARGS work as there. Needs Visual Studio,
# CMake, Git and Python (python or py on the PATH, to unpack the segmentation model).
param(
    [Parameter(Mandatory = $true)][string]$OutDir
)
$ErrorActionPreference = 'Stop'
# Windows PowerShell's download progress bar slows Invoke-WebRequest many times over.
$ProgressPreference = 'SilentlyContinue'

$SherpaVersion = 'v2.0.3'
$OrtVersion = '1.28.0'
$OrtSha256 = '769d1d3ea8ab6cd69f737c9dd4d4462aa4ad0ccfa106eaf506efc40d7bead5db'
$SegmentationFile = 'sherpa-onnx-pyannote-segmentation-3-0.tar.bz2'
$SegmentationUrl = "https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-segmentation-models/$SegmentationFile"
$SegmentationSha256 = '24615ee884c897d9d2ba09bb4d30da6bb1b15e685065962db5b02e76e4996488'
$EmbeddingFile = '3dspeaker_speech_campplus_sv_zh_en_16k-common_advanced.onnx'
$EmbeddingUrl = "https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/$EmbeddingFile"
$EmbeddingSha256 = '53cab20ba8f2eb2f6e2d89ecc18e88ef3222169b61b4419cbc13666744a4574b'
$Deps = @('kaldi_native_fbank', 'kaldi_native_io', 'kissfft', 'openfst', 'utf8proc', 'kaldifst', 'kaldi_decoder',
          'kaldi_hmm_gmm', 'simple-sentencepiece', 'json', 'hclust_cpp')

$here = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
New-Item -ItemType Directory -Force -Path "$OutDir\licenses" | Out-Null
$OutDir = (Resolve-Path $OutDir).Path
# A short folder on the system drive: MSBuild's file tracking fails past Windows' 260-character paths.
$work = Join-Path "$env:SystemDrive\" ("d" + (Get-Random -Maximum 99999))
New-Item -ItemType Directory -Path $work | Out-Null

# Fetch-Checked <url> <file> <sha256>: downloads (or copies from LUMENIS_DIARIZATION_MODELS) and checks.
function Fetch-Checked([string]$Url, [string]$File, [string]$Sha256) {
    $name = Split-Path $File -Leaf
    if ($env:LUMENIS_DIARIZATION_MODELS -and (Test-Path (Join-Path $env:LUMENIS_DIARIZATION_MODELS $name))) {
        Copy-Item (Join-Path $env:LUMENIS_DIARIZATION_MODELS $name) $File
    } else {
        Write-Host "build-diarization: fetching $Url"
        Invoke-WebRequest -Uri $Url -OutFile $File -TimeoutSec 600
    }
    Write-Host "build-diarization: $name, $((Get-Item $File).Length) bytes"
    if ((Get-FileHash -Algorithm SHA256 $File).Hash.ToLower() -ne $Sha256) { throw "$name does not match its SHA-256" }
}

try {
    # ONNX Runtime from Microsoft's NuGet package.
    $package = Join-Path $work 'onnxruntime.zip'
    if ($env:LUMENIS_ONNXRUNTIME_NUPKG) {
        Copy-Item $env:LUMENIS_ONNXRUNTIME_NUPKG $package
    } else {
        Invoke-WebRequest -Uri "https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/$OrtVersion/microsoft.ml.onnxruntime.$OrtVersion.nupkg" `
            -OutFile $package
    }
    if ((Get-FileHash -Algorithm SHA256 $package).Hash.ToLower() -ne $OrtSha256) {
        throw 'the ONNX Runtime package does not match its SHA-256'
    }
    Expand-Archive -Path $package -DestinationPath "$work\ort"
    $ortInclude = "$work\ort\build\native\include"
    $ortLib = "$work\ort\runtimes\win-x64\native"

    # sherpa-onnx with only the C API and speaker diarization.
    git clone --quiet --depth 1 --branch $SherpaVersion https://github.com/k2-fsa/sherpa-onnx "$work\sherpa"
    if ($LASTEXITCODE -ne 0) { throw "cloning sherpa-onnx $SherpaVersion failed" }
    $env:SHERPA_ONNXRUNTIME_INCLUDE_DIR = $ortInclude
    $env:SHERPA_ONNXRUNTIME_LIB_DIR = $ortLib
    # location_onnxruntime_lib2, the import library: sherpa-onnx's cmake/onnxruntime.cmake sets it only for its GPU
    # build, and an imported library without it is a configuration error (CI, 2026-12-07).
    $opts = @('-DBUILD_SHARED_LIBS=ON', "-DCMAKE_INSTALL_PREFIX=$work\sherpa-install",
              "-Dlocation_onnxruntime_lib2=$ortLib\onnxruntime.lib",
              '-DSHERPA_ONNX_USE_PRE_INSTALLED_ONNXRUNTIME_IF_AVAILABLE=ON',
              '-DSHERPA_ONNX_ENABLE_C_API=ON', '-DSHERPA_ONNX_ENABLE_SPEAKER_DIARIZATION=ON',
              '-DSHERPA_ONNX_ENABLE_TTS=OFF', '-DSHERPA_ONNX_ENABLE_PORTAUDIO=OFF', '-DSHERPA_ONNX_ENABLE_WEBSOCKET=OFF',
              '-DSHERPA_ONNX_ENABLE_PYTHON=OFF', '-DSHERPA_ONNX_ENABLE_JNI=OFF', '-DSHERPA_ONNX_ENABLE_BINARY=OFF',
              '-DSHERPA_ONNX_ENABLE_TESTS=OFF', '-DSHERPA_ONNX_ENABLE_CHECK=OFF', '-DSHERPA_ONNX_ENABLE_GPU=OFF')
    if ($env:LUMENIS_SHERPA_CMAKE_ARGS) { $opts += $env:LUMENIS_SHERPA_CMAKE_ARGS -split '\s+' | Where-Object { $_ } }
    cmake -S "$work\sherpa" -B "$work\sherpa-build" -G 'Visual Studio 17 2022' -A x64 @opts
    if ($LASTEXITCODE -ne 0) { throw 'configuring sherpa-onnx failed' }
    cmake --build "$work\sherpa-build" --config Release --parallel
    if ($LASTEXITCODE -ne 0) { throw 'building sherpa-onnx failed' }
    cmake --install "$work\sherpa-build" --config Release
    if ($LASTEXITCODE -ne 0) { throw 'installing sherpa-onnx failed' }

    # Our program on its C API.
    cmake -S "$here\tools\diarize" -B "$work\diarize-build" -G 'Visual Studio 17 2022' -A x64 "-DSHERPA_ONNX_DIR=$work\sherpa-install" "-DONNXRUNTIME_LIB_DIR=$ortLib"
    if ($LASTEXITCODE -ne 0) { throw 'configuring lumenis-diarize failed' }
    cmake --build "$work\diarize-build" --config Release
    if ($LASTEXITCODE -ne 0) { throw 'building lumenis-diarize failed' }

    # The folder: the program, the DLLs it loads from beside it, the models and the licences.
    Copy-Item "$work\diarize-build\Release\lumenis-diarize.exe" $OutDir
    Write-Host 'build-diarization: gathering the folder'
    # Every DLL it installed but the C++ wrapper's, which is not used: on Windows the C API's DLL can need others of
    # sherpa-onnx's beside it, and a program missing a DLL waits on an error box nobody closes (CI, 2026-12-07).
    Get-ChildItem "$work\sherpa-install" -Recurse -Filter '*.dll' | Where-Object { $_.Name -notlike 'sherpa-onnx-cxx-api*' } |
        Copy-Item -Destination $OutDir
    Get-ChildItem $ortLib -Filter '*.dll' | Copy-Item -Destination $OutDir
    Copy-Item "$work\ort\LICENSE" "$OutDir\licenses\onnxruntime-LICENSE.txt"
    Copy-Item "$work\ort\ThirdPartyNotices.txt" "$OutDir\licenses\onnxruntime-ThirdPartyNotices.txt"
    Copy-Item "$work\sherpa\LICENSE" "$OutDir\licenses\sherpa-onnx-LICENSE.txt"
    $cache = Get-Content "$work\sherpa-build\CMakeCache.txt"
    foreach ($dep in $Deps) {
        $upper = $dep.ToUpper()
        $line = $cache | Where-Object { $_ -like "FETCHCONTENT_SOURCE_DIR_${upper}:*" } | Select-Object -First 1
        $src = if ($line -and ($line -split '=', 2)[1]) { ($line -split '=', 2)[1] } else { "$work\sherpa-build\_deps\$dep-src" }
        $licence = Get-ChildItem $src -File | Where-Object { $_.Name -like 'LICENSE*' -or $_.Name -like 'COPYING*' } |
            Select-Object -First 1
        if (-not $licence) { throw "no licence found for $dep in $src" }
        Copy-Item $licence.FullName "$OutDir\licenses\$dep-$($licence.Name)"
        # A licence file that points to a LICENSES folder of texts (kissfft's COPYING: "BSD-3-Clause OR Unlicense").
        if (Test-Path "$src\LICENSES") {
            Get-ChildItem "$src\LICENSES" -File | ForEach-Object { Copy-Item $_.FullName "$OutDir\licenses\$dep-$($_.Name)" }
        }
    }

    Write-Host 'build-diarization: the models'
    $segmentation = Join-Path $work $SegmentationFile
    Fetch-Checked $SegmentationUrl $segmentation $SegmentationSha256
    # Python's tarfile: on the hosted runners both Git's GNU tar and Windows' own tar.exe hung on this .tar.bz2 for hours
    # (CI, 2026-12-07).
    Write-Host "build-diarization: unpacking $SegmentationFile"
    $python = if (Get-Command python -ErrorAction SilentlyContinue) { 'python' } else { 'py' }
    & $python -c "import sys, tarfile; tarfile.open(sys.argv[1]).extractall(sys.argv[2])" $segmentation $work
    if ($LASTEXITCODE -ne 0) { throw "unpacking $SegmentationFile failed" }
    Write-Host "build-diarization: unpacked $SegmentationFile"
    Copy-Item "$work\sherpa-onnx-pyannote-segmentation-3-0\model.onnx" "$OutDir\pyannote-segmentation-3.0.onnx"
    Copy-Item "$work\sherpa-onnx-pyannote-segmentation-3-0\LICENSE" "$OutDir\licenses\pyannote-segmentation-3.0-LICENSE.txt"
    $embedding = Join-Path $work $EmbeddingFile
    Fetch-Checked $EmbeddingUrl $embedding $EmbeddingSha256
    Copy-Item $embedding "$OutDir\3dspeaker-campplus-zh-en.onnx"
    # The model is Apache-2.0 (its page on ModelScope; THIRD-PARTY-NOTICES.md): the licence's text, which sherpa-onnx's is.
    Copy-Item "$work\sherpa\LICENSE" "$OutDir\licenses\3dspeaker-campplus-zh-en-LICENSE.txt"

    # It runs where it is: on two seconds of silence it loads both models and finds nobody speaking.
    $silence = Join-Path $work 'silence.wav'
    $header = [System.Text.Encoding]::ASCII
    $w = New-Object System.IO.BinaryWriter([System.IO.File]::Create($silence))
    $w.Write($header.GetBytes('RIFF')); $w.Write([int32](36 + 64000)); $w.Write($header.GetBytes('WAVEfmt '))
    $w.Write([int32]16); $w.Write([int16]1); $w.Write([int16]1); $w.Write([int32]16000); $w.Write([int32]32000)
    $w.Write([int16]2); $w.Write([int16]16); $w.Write($header.GetBytes('data')); $w.Write([int32]64000)
    $w.Write((New-Object byte[] 64000)); $w.Close()
    # Run with a time limit: a program that cannot start (a DLL missing) would otherwise wait for ever.
    Write-Host 'build-diarization: running lumenis-diarize on silence'
    Get-ChildItem $OutDir -Filter '*.dll' | Format-Table Name, Length
    $stdout = Join-Path $work 'out.txt'
    $stderr = Join-Path $work 'err.txt'
    $run = Start-Process -FilePath "$OutDir\lumenis-diarize.exe" -NoNewWindow -PassThru -RedirectStandardOutput $stdout `
        -RedirectStandardError $stderr -ArgumentList @('--segmentation', "`"$OutDir\pyannote-segmentation-3.0.onnx`"",
            '--embedding', "`"$OutDir\3dspeaker-campplus-zh-en.onnx`"", "`"$silence`"")
    # Reading the handle now keeps the exit code: Start-Process's object reports none for a process that ended unread.
    $null = $run.Handle
    if (-not $run.WaitForExit(300000)) {
        $run.Kill()
        throw 'lumenis-diarize did not finish within five minutes (a DLL missing?)'
    }
    $result = Get-Content $stdout -Raw
    if ($run.ExitCode -ne 0 -or "$result" -notmatch '"segments": \[\]') {
        Write-Host (Get-Content $stderr -Raw)
        throw "lumenis-diarize does not run ($($run.ExitCode)): $result"
    }
    Write-Host "build-diarization: sherpa-onnx $SherpaVersion, ONNX Runtime $OrtVersion in $OutDir"
    Get-ChildItem $OutDir | Format-Table Name, Length
} finally {
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
