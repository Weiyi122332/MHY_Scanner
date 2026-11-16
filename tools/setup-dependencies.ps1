param([ValidateRange(1,32)][int] $Jobs = 4)
. "$PSScriptRoot/environment.ps1"
$toolchain = Get-Toolchain
$deps = Join-Path $ProjectRoot '.deps'
$manifest = Get-Content -LiteralPath "$PSScriptRoot/dependencies.json" -Raw | ConvertFrom-Json
New-Item -ItemType Directory -Force -Path $deps | Out-Null

function Get-Archive($Spec, [string] $Name) {
    $archive = Join-Path $deps $Name
    if (!(Test-Path -LiteralPath $archive)) {
        Write-Host "Downloading $Name"
        Invoke-Checked 'curl.exe' @('--fail', '--location', '--retry', '3', '--output', $archive, $Spec.url)
    }
    if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $Spec.sha256) {
        throw "Checksum mismatch: $archive. Remove the archive and retry."
    }
    return $archive
}

function Expand-Sdk($Spec, [string] $ArchiveName, [string] $Directory, [string] $Marker) {
    $target = Join-Path $deps $Directory
    if (Test-Path -LiteralPath (Join-Path $target $Marker)) { return }
    $archive = Get-Archive $Spec $ArchiveName
    New-Item -ItemType Directory -Force -Path $target | Out-Null
    Push-Location $target
    try { Invoke-Checked $toolchain.CMake @('-E', 'tar', 'xf', $archive) } finally { Pop-Location }
}

Expand-Sdk $manifest.qt 'qtbase.7z' 'Qt' 'lib/cmake/Qt6/Qt6Config.cmake'
Expand-Sdk $manifest.qttranslations 'qttranslations.7z' 'Qt' 'translations/qtbase_zh_CN.qm'
Expand-Sdk $manifest.webview2 'webview2.zip' 'webview2' 'build/native/include/WebView2.h'
Expand-Sdk $manifest.ffmpeg 'ffmpeg-pinned.zip' 'ffmpeg' ($manifest.ffmpeg.directory + '/bin/avformat-63.dll')

foreach ($name in @('opencv', 'opencv_contrib')) {
    $spec = $manifest.$name
    $destination = Join-Path $deps $name
    if (!(Test-Path -LiteralPath "$destination/.git")) {
        Invoke-Checked 'git.exe' @('clone', '--depth', '1', '--branch', $spec.version, $spec.url, $destination)
    }
    $revision = & git.exe -C $destination rev-parse HEAD
    if ($LASTEXITCODE -ne 0 -or $revision -ne $spec.commit) { throw "Unexpected source revision: $name" }
}

$installed = Join-Path $deps 'opencv-install'
if (!(Test-Path -LiteralPath "$installed/x64/vc17/staticlib/opencv_wechat_qrcode4120.lib")) {
    $opencvBuild = Join-Path $deps 'opencv-build'
    Invoke-Checked $toolchain.CMake @('-S', "$deps/opencv", '-B', $opencvBuild, '-G', 'Visual Studio 17 2022', '-A', 'x64',
        "-DCMAKE_INSTALL_PREFIX=$installed", "-DOPENCV_EXTRA_MODULES_PATH=$deps/opencv_contrib/modules",
        '-DBUILD_LIST=core,imgproc,imgcodecs,objdetect,wechat_qrcode,dnn', '-DBUILD_SHARED_LIBS=OFF', '-DBUILD_WITH_STATIC_CRT=OFF',
        '-DBUILD_TESTS=OFF', '-DBUILD_PERF_TESTS=OFF', '-DBUILD_EXAMPLES=OFF', '-DBUILD_opencv_apps=OFF',
        '-DBUILD_opencv_python2=OFF', '-DBUILD_opencv_python3=OFF', '-DBUILD_opencv_gapi=OFF', '-DBUILD_JAVA=OFF',
        '-DWITH_ADE=OFF', '-DWITH_IPP=OFF', '-DWITH_OPENCL=OFF', '-DWITH_FFMPEG=OFF', '-DWITH_MSMF=OFF',
        '-DWITH_WEBP=OFF', '-DWITH_TIFF=OFF', '-DWITH_OPENEXR=OFF', '-DWITH_OPENJPEG=OFF', '-DOPENCV_DNN_OPENCL=OFF')
    Invoke-Checked $toolchain.CMake @('--build', $opencvBuild, '--config', 'Release', '--parallel', "$Jobs", '--', '/nodeReuse:false')
    Invoke-Checked $toolchain.CMake @('--install', $opencvBuild, '--config', 'Release')
}
Write-Host 'Native dependencies are ready.'
