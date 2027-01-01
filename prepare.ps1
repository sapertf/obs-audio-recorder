# Development only. End users only need the setup EXE.
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot
New-Item -ItemType Directory -Path build -Force | Out-Null
function Get-VerifiedArchive([string]$Url,[string]$File,[string]$SHA256) {
    if (!(Test-Path -LiteralPath $File)) {
        curl.exe --fail --location --proto '=https' --retry 2 --output $File $Url
        if ($LASTEXITCODE) { throw "Could not download $Url" }
    }
    if ((Get-FileHash -LiteralPath $File -Algorithm SHA256).Hash -ne $SHA256) {
        throw "Unexpected SHA256 for $File. Check your download before continuing."
    }
}
Get-VerifiedArchive 'https://ffmpeg.org/releases/ffmpeg-7.1.tar.xz' 'build\ffmpeg-7.1.tar.xz' '40973D44970DBC83EF302B0609F2E74982BE2D85916DD2EE7472D30678A7ABE6'
tar.exe -xf build\ffmpeg-7.1.tar.xz -C build ffmpeg-7.1/libavformat ffmpeg-7.1/libavcodec ffmpeg-7.1/libavutil
if ($LASTEXITCODE) { throw 'FFmpeg header extraction failed.' }
Get-VerifiedArchive 'https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_683/qt6_683/qt.qt6.683.win64_msvc2022_64/6.8.3-0-202503201308qtbase-Windows-Windows_11_23H2-MSVC2022-Windows-Windows_11_23H2-X86_64.7z' 'build\qtbase.7z' '41688269FAC0565DB956C66D9EECAE777D16197E0C02CD81B88640C1F5D73D3F'
Get-VerifiedArchive 'https://codeload.github.com/FFmpeg/FFmpeg/tar.gz/refs/tags/n8.1' 'build\n8.1.tar.gz' 'DD308201BB1239A1B73185F80C6B4121F4EFDFA424A009CE544FD00BF736BB2E'
tar.exe -xf build\n8.1.tar.gz -C build FFmpeg-n8.1/libavformat FFmpeg-n8.1/libavcodec FFmpeg-n8.1/libavutil
if ($LASTEXITCODE) { throw 'FFmpeg 8 header extraction failed.' }
$tool = Join-Path $env:ProgramFiles '7-Zip\7z.exe'
if (!(Test-Path -LiteralPath $tool)) { $tool=(Get-Command 7z.exe).Source }
& $tool x -y -obuild\qt build\qtbase.7z 'include\*' 'lib\Qt6Core.lib' 'lib\Qt6Gui.lib' 'lib\Qt6Widgets.lib'
if ($LASTEXITCODE) { throw 'Qt extraction failed.' }
