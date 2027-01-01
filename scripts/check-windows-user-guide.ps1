# After the .msi is installed (CI's and the release's installer gates): the user guide is beside the program in
# share\doc\cutthulhu, and the Start menu's Cutthulhu folder holds a shortcut to it next to the program's
# (cmake/UserGuide.cmake). The shortcut is looked for in the all-users and the current user's Start menu, since
# CPack's WiX installs per machine or per user by the CMake version.
param(
    [string]$InstallDir = "$env:ProgramFiles\Cutthulhu",
    [string]$Product = 'Cutthulhu'
)
$ErrorActionPreference = 'Stop'

$pdf = Join-Path $InstallDir "share\doc\cutthulhu\$Product User Guide.pdf"
if (-not (Test-Path -LiteralPath $pdf)) {
    Get-ChildItem -Recurse (Join-Path $InstallDir 'share') -ErrorAction SilentlyContinue | ForEach-Object { Write-Host $_.FullName }
    Write-Error "The user guide is not installed: $pdf"
    exit 1
}

$folders = @(
    (Join-Path $env:ProgramData "Microsoft\Windows\Start Menu\Programs\$Product"),
    (Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\$Product")
)
$shell = New-Object -ComObject WScript.Shell
foreach ($folder in $folders) {
    if (-not (Test-Path -LiteralPath $folder)) { continue }
    Write-Host "Start menu folder ${folder}:"
    Get-ChildItem -LiteralPath $folder | ForEach-Object { Write-Host "  $($_.Name)" }
    $link = Join-Path $folder "$Product User Guide.lnk"
    if (-not (Test-Path -LiteralPath $link)) { continue }
    $shortcut = $shell.CreateShortcut($link)
    # WiX's advertised shortcuts have no plain target; a non-advertised one must point at the PDF.
    if ($shortcut.TargetPath -and ((Resolve-Path -LiteralPath $shortcut.TargetPath).Path -ne (Resolve-Path -LiteralPath $pdf).Path)) {
        Write-Error "The Start menu shortcut points at $($shortcut.TargetPath), not $pdf"
        exit 1
    }
    Write-Host "The user guide and its Start menu shortcut are installed: $link"
    exit 0
}
Write-Error "No '$Product User Guide' shortcut in the Start menu's $Product folder"
exit 1
