param([switch] $SkipTests)
. "$PSScriptRoot/environment.ps1"
$toolchain = Get-Toolchain
& "$PSScriptRoot/setup-dependencies.ps1"
$manifest = Get-Content -LiteralPath "$PSScriptRoot/dependencies.json" -Raw | ConvertFrom-Json
$ffmpeg = Join-Path "$ProjectRoot/.deps/ffmpeg" $manifest.ffmpeg.directory
Invoke-Checked $toolchain.CMake @('-S', $ProjectRoot, '-B', "$ProjectRoot/build", '-G', 'Visual Studio 17 2022', '-A', 'x64', "-DFFMPEG_ROOT=$ffmpeg")
Invoke-Checked $toolchain.CMake @('--build', "$ProjectRoot/build", '--config', 'Release', '--parallel', '1', '--', '/nodeReuse:false')
if (!$SkipTests) { & "$PSScriptRoot/test.ps1" }

$appDir = Join-Path $ProjectRoot 'app'
New-Item -ItemType Directory -Force -Path "$appDir/licenses" | Out-Null
Copy-Item -LiteralPath "$ProjectRoot/build/Release/MHY_Scanner.exe", "$ProjectRoot/build/Release/MHY_Scanner-cli.exe" -Destination $appDir -Force
foreach ($pattern in @('avcodec-*.dll', 'avformat-*.dll', 'avutil-*.dll', 'swscale-*.dll', 'swresample-*.dll')) {
    Get-ChildItem -Path "$ffmpeg/bin/$pattern" | Copy-Item -Destination $appDir -Force
}
Copy-Item -LiteralPath "$ProjectRoot/ScanModel" -Destination $appDir -Recurse -Force
New-Item -ItemType Directory -Force -Path "$appDir/translations" | Out-Null
Copy-Item -LiteralPath "$ProjectRoot/.deps/Qt/translations/qtbase_zh_CN.qm" -Destination "$appDir/translations" -Force
$oldVcInstall = $env:VCINSTALLDIR
try {
    $env:VCINSTALLDIR = Join-Path $toolchain.VS 'VC/'
    Invoke-Checked "$ProjectRoot/.deps/Qt/bin/windeployqt.exe" @('--release', '--no-translations', '--no-system-d3d-compiler', '--no-opengl-sw', '--no-compiler-runtime', '--dir', $appDir, "$appDir/MHY_Scanner.exe")
} finally { $env:VCINSTALLDIR = $oldVcInstall }
$redistVersion = Get-ChildItem -LiteralPath (Join-Path $toolchain.VS 'VC/Redist/MSVC') -Directory | Where-Object { $_.Name -match '^14\.' } | Sort-Object Name -Descending | Select-Object -First 1
if (!$redistVersion) { throw 'MSVC x64 runtime redistributable DLLs not found.' }
$runtime = Join-Path $redistVersion.FullName 'x64/Microsoft.VC143.CRT'
Get-ChildItem -LiteralPath $runtime -Filter '*.dll' | Copy-Item -Destination $appDir -Force
Copy-Item -LiteralPath "$ProjectRoot/LICENSE", "$ProjectRoot/THIRD_PARTY_NOTICES.md" -Destination $appDir -Force
Copy-Item -LiteralPath "$ProjectRoot/3rdparty/nlohmann/LICENSE.MIT" -Destination "$appDir/licenses/nlohmann-MIT.txt" -Force
Copy-Item -LiteralPath "$ProjectRoot/.deps/opencv/LICENSE" -Destination "$appDir/licenses/OpenCV-Apache-2.0.txt" -Force
if (Test-Path -LiteralPath "$ffmpeg/LICENSE.txt") { Copy-Item -LiteralPath "$ffmpeg/LICENSE.txt" -Destination "$appDir/licenses/FFmpeg-GPL.txt" -Force }
if (Test-Path -LiteralPath "$ProjectRoot/licenses") { Copy-Item -Path "$ProjectRoot/licenses/*" -Destination "$appDir/licenses" -Recurse -Force }
"[Paths]`r`nPlugins=." | Set-Content -LiteralPath "$appDir/qt.conf" -Encoding ascii
Write-Host "Ready: $appDir/MHY_Scanner.exe (or run.bat)"
