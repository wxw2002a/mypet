[CmdletBinding()]
param(
    [string] $ZigPath,
    [string] $OutputDirectory,
    [Alias('RcodesignPath')]
    [string] $SignerPath,
    [string] $WslLldDirectory
)

$ErrorActionPreference = 'Stop'
$workspace = Split-Path -Parent $PSScriptRoot
$work = Join-Path $PSScriptRoot 'build-arm64'
$appName = 'Little Hippo.app'
$zipName = 'LittleHippo-Mac-AppleSilicon.zip'
if (!$OutputDirectory) {
    $OutputDirectory = Join-Path $workspace 'Pets/Little-Hippo/macos-apple-silicon'
}
if (!$SignerPath -or !(Test-Path -LiteralPath $SignerPath -PathType Leaf)) {
    throw 'Provide rcodesign.exe via -SignerPath so the app bundle can be signed.'
}
$SignerPath = (Resolve-Path -LiteralPath $SignerPath).Path

if (!$ZigPath) {
    $zig = Get-Command zig.exe -ErrorAction SilentlyContinue
    if ($zig) { $ZigPath = $zig.Source }
}
if (!$ZigPath) {
    $ZigPath = Join-Path $env:TEMP 'little-hippo-toolchains/zig-x86_64-windows-0.15.2/zig.exe'
    if (!(Test-Path -LiteralPath $ZigPath -PathType Leaf)) {
        $ZigPath = Join-Path $env:TEMP 'little-hippo-toolchains/pypi-0.15.2/ziglang/zig.exe'
    }
}
if (!(Test-Path -LiteralPath $ZigPath -PathType Leaf)) {
    throw 'Pass the Windows Zig compiler executable with -ZigPath or put zig.exe on PATH.'
}
$ZigPath = (Resolve-Path -LiteralPath $ZigPath).Path

$pythonLauncher = Get-Command py.exe -ErrorAction SilentlyContinue
$python = if ($pythonLauncher) {
    & $pythonLauncher.Source '-3' '-c' 'import sys; print(sys.executable)'
    if ($LASTEXITCODE -ne 0) { throw 'The Windows Python launcher could not find Python 3.' }
} else {
    (Get-Command python.exe).Source
}
$mainSource = Join-Path $PSScriptRoot 'main.mm'
$sharedInput = Join-Path $workspace 'LittleHippoNative/input.cpp'
$tbd = Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'stubs') -Filter '*.tbd' |
    Where-Object Name -ne 'ServiceManagement.tbd' |
    Sort-Object Name | Select-Object -ExpandProperty FullName

New-Item -ItemType Directory -Path $work -Force | Out-Null
$thin = Join-Path $work 'LittleHippoMac-aarch64'
$mainObject = Join-Path $work 'main-aarch64.o'
$inputObject = Join-Path $work 'input-aarch64.o'
$target = 'aarch64-macos.11.0'
$compile = @('-target', $target, '-std=c++20', '-O2', '-Wall', '-Wextra', '-fno-exceptions', '-fno-rtti')
Write-Output 'Building Little Hippo for Apple silicon.'
& $ZigPath 'c++' @compile -fobjc-arc '-fobjc-runtime=macosx-11.0' -fno-objc-exceptions `
    -c $mainSource -o $mainObject
if ($LASTEXITCODE -ne 0) { throw 'Compiling the macOS app failed.' }
& $ZigPath 'c++' @compile -c $sharedInput -o $inputObject
if ($LASTEXITCODE -ne 0) { throw 'Compiling the macOS gestures failed.' }

if ($WslLldDirectory) {
    $systemLibrary = Join-Path (Split-Path -Parent $ZigPath) 'lib/libc/darwin/libSystem.tbd'
    $wslInputs = @($mainObject, $inputObject, $systemLibrary) + $tbd | ForEach-Object {
        & wsl.exe --exec wslpath -a $_
        if ($LASTEXITCODE -ne 0) { throw "WSL could not resolve $_" }
    }
    $outputDirectoryInWsl = & wsl.exe --exec wslpath -a $work
    if ($LASTEXITCODE -ne 0) { throw 'WSL could not resolve the build directory.' }
    $wslOutput = "$outputDirectoryInWsl/LittleHippoMac-aarch64"
    $libraries = "$WslLldDirectory/usr/lib/x86_64-linux-gnu"
    $linker = "$WslLldDirectory/usr/bin/ld64.lld-18"
    & wsl.exe --exec env "LD_LIBRARY_PATH=$libraries" $linker -arch arm64 `
        -platform_version macos 11.0 11.0 -dead_strip -headerpad 0x1000 @wslInputs -o $wslOutput
} else {
    & $ZigPath 'c++' -target $target $mainObject $inputObject @tbd '-Wl,-dead_strip' '-Wl,-headerpad,100' -o $thin
}
if ($LASTEXITCODE -ne 0) { throw 'Linking the Apple silicon executable failed.' }

$stagedApp = Join-Path $work $appName
$contents = Join-Path $stagedApp 'Contents'
$resources = Join-Path $contents 'Resources'
New-Item -ItemType Directory -Path $contents -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Info.plist') -Destination $contents -Force
& $python (Join-Path $PSScriptRoot 'pack_assets.py') --output $resources
if ($LASTEXITCODE -ne 0) { throw 'Packing the macOS artwork failed. Python 3 with Pillow is required.' }

$stagedZip = Join-Path $work $zipName
& $python (Join-Path $PSScriptRoot 'bundle.py') `
    --arm64 $thin --app $stagedApp --zip $stagedZip --signer $SignerPath
if ($LASTEXITCODE -ne 0) { throw 'Packaging the Apple silicon app failed.' }

$publishedApp = Join-Path $OutputDirectory $appName
New-Item -ItemType Directory -Path $publishedApp -Force | Out-Null
Copy-Item -LiteralPath $contents -Destination $publishedApp -Recurse -Force
Copy-Item -LiteralPath $stagedZip -Destination (Join-Path $OutputDirectory $zipName) -Force
Write-Output "Built $(Join-Path $OutputDirectory $zipName)"
