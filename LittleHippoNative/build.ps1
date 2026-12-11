[CmdletBinding()]
param(
    [string] $VisualStudioPath,
    [string] $OutputDirectory
)

$ErrorActionPreference = 'Stop'
$workRoot = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $PSScriptRoot 'build'
$publishDir = if ($OutputDirectory) { $OutputDirectory } else {
    Join-Path $workRoot 'Pets/Little-Hippo/desktop-v2'
}
$appName = 'LittleHippoV2.exe'
$sources = @(Join-Path $PSScriptRoot 'main.cpp')
if (!(Test-Path -LiteralPath $sources[0] -PathType Leaf)) {
    throw 'LittleHippoNative/main.cpp is required.'
}
$inputSource = Join-Path $PSScriptRoot 'input.cpp'
if (Test-Path -LiteralPath $inputSource -PathType Leaf) {
    $sources += $inputSource
}

if (!$VisualStudioPath) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    if (Test-Path -LiteralPath $vswhere -PathType Leaf) {
        $VisualStudioPath = & $vswhere -latest -products '*' `
            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    }
}
if (!$VisualStudioPath) {
    throw 'Install Visual Studio C++ x64 build tools, or provide the installation root with -VisualStudioPath.'
}
$developerCmd = Join-Path $VisualStudioPath 'Common7/Tools/VsDevCmd.bat'
if (!(Test-Path -LiteralPath $developerCmd -PathType Leaf)) {
    throw "Visual Studio developer command not found at $developerCmd"
}

$pythonLauncher = Get-Command 'py.exe' -ErrorAction SilentlyContinue
$packer = Join-Path $PSScriptRoot 'pack_art.py'
if ($pythonLauncher) {
    & $pythonLauncher.Source -3 $packer --output $buildDir
} else {
    & python.exe $packer --output $buildDir
}
if ($LASTEXITCODE -ne 0) {
    throw 'Packing the Little Hippo artwork failed. Python 3 with Pillow is required.'
}

$bootstrap = 'call "' + $developerCmd + '" -no_logo -arch=x64 -host_arch=x64 >nul && set'
$developerEnvironment = & $env:ComSpec /d /c $bootstrap
if ($LASTEXITCODE -ne 0) {
    throw 'Visual Studio failed to configure the x64 build environment.'
}

# Restore the caller's environment after using the developer toolchain.
$originalEnvironment = @{}
try {
    foreach ($entry in $developerEnvironment) {
        if ($entry -match '^([^=]+)=(.*)$') {
            $name = $Matches[1]
            $originalEnvironment[$name] = [Environment]::GetEnvironmentVariable($name)
            [Environment]::SetEnvironmentVariable($name, $Matches[2])
        }
    }

    Push-Location -LiteralPath $buildDir
    try {
        & rc.exe /nologo /fo pet.res pet.rc
        if ($LASTEXITCODE -ne 0) { throw 'Win32 resource compilation failed.' }

        & cl.exe /nologo /std:c++20 /permissive- /utf-8 /EHsc /MT /O2 /W4 /Gy /Gw `
            /DUNICODE /D_UNICODE "/Fe:$appName" @sources pet.res /link `
            /SUBSYSTEM:WINDOWS /MACHINE:X64 /MANIFEST:NO /INCREMENTAL:NO /OPT:REF /OPT:ICF `
            user32.lib gdi32.lib comctl32.lib windowscodecs.lib ole32.lib shell32.lib dwmapi.lib advapi32.lib
        if ($LASTEXITCODE -ne 0) { throw 'Little Hippo native compilation failed.' }
    } finally {
        Pop-Location
    }
} finally {
    foreach ($name in $originalEnvironment.Keys) {
        [Environment]::SetEnvironmentVariable($name, $originalEnvironment[$name])
    }
}

New-Item -ItemType Directory -Path $publishDir -Force | Out-Null
$published = Join-Path $publishDir $appName
Copy-Item -LiteralPath (Join-Path $buildDir $appName) -Destination $published -Force
Write-Output "Built $published"
