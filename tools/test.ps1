. "$PSScriptRoot/environment.ps1"
$toolchain = Get-Toolchain
$ctest = Join-Path (Split-Path -Parent $toolchain.CMake) 'ctest.exe'
$oldPath = $env:PATH
$oldPlugins = $env:QT_PLUGIN_PATH
$oldPlatform = $env:QT_QPA_PLATFORM
try {
    $env:PATH = "$ProjectRoot/.deps/Qt/bin;$ProjectRoot/build/Release;$oldPath"
    $env:QT_PLUGIN_PATH = "$ProjectRoot/.deps/Qt/plugins"
    $env:QT_QPA_PLATFORM = 'offscreen'
    Invoke-Checked $ctest @('--test-dir', "$ProjectRoot/build", '-C', 'Release', '--output-on-failure')
} finally {
    $env:PATH = $oldPath
    $env:QT_PLUGIN_PATH = $oldPlugins
    $env:QT_QPA_PLATFORM = $oldPlatform
}
