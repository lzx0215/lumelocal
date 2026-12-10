[CmdletBinding()]
param(
    [string]$VsRoot,
    [string]$Destination,
    [switch]$StageOnly
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$source = Join-Path $root 'native-rebuild'
$build = Join-Path $root 'build-artifacts/native-rebuild/release'
if (-not $Destination) { $Destination = Join-Path $root 'dist/LocalDesktop' }
$Destination = [IO.Path]::GetFullPath($Destination)
if (Test-Path -LiteralPath $Destination) {
    throw "Choose a new output directory to preserve the existing app and its wallpaper library: $Destination"
}
if (-not $StageOnly) {
    if (-not $env:VSCMD_VER) {
        if (-not $VsRoot) {
            $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
            $VsRoot = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        }
        if (-not $VsRoot) { throw 'Specify -VsRoot with the path to the x64 Visual Studio Build Tools installation.' }
        $vars = (Resolve-Path -LiteralPath (Join-Path $VsRoot 'VC/Auxiliary/Build/vcvars64.bat')).Path
        $batchEnv = & cmd.exe /d /c ('call "' + $vars + '" >nul && set')
        if ($LASTEXITCODE) { throw 'Failed to initialize the x64 compiler.' }
        foreach ($line in $batchEnv) {
            if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
        }
    }
    Push-Location $source
    try {
        & chcp.com 65001 | Out-Null
        & cmake --preset windows-release -DLUME_NOTIFICATION_IDENTITY=OFF
        if ($LASTEXITCODE) { throw 'CMake configure failed.' }
        & cmake --build --preset windows-release --target LumeShell LumeIconHost --parallel 6
        if ($LASTEXITCODE) { throw 'Native build failed.' }
    } finally { Pop-Location }
}

$asset = 'mpv-x86_64-20261209-git-afd386480c.7z'
$download = 'https://github.com/shinchiro/mpv-winbuild-cmake/releases/download/20261209/' + $asset
$expected = '0cccb9d22b802d041d32c5d607d8ba8096c7275c114ed3403340359099373166'
$cache = Join-Path $root 'build-artifacts/dependencies'
$bundle = Join-Path $cache $asset
[IO.Directory]::CreateDirectory($cache) | Out-Null
if (-not (Test-Path -LiteralPath $bundle)) {
    $partial = "$bundle.download-$([guid]::NewGuid().ToString('N'))"
    & curl.exe --fail --location --retry 2 --output $partial $download
    if ($LASTEXITCODE -or (Get-FileHash -LiteralPath $partial).Hash -ne $expected) { throw 'mpv download or digest check failed.' }
    Move-Item -LiteralPath $partial -Destination $bundle
}
if ((Get-FileHash -LiteralPath $bundle).Hash -ne $expected) { throw 'Unexpected mpv archive SHA-256.' }

# Assemble beside the final directory so publication is a single rename.
$parent = [IO.Path]::GetDirectoryName($Destination)
$stage = Join-Path $parent ('.staging-' + [guid]::NewGuid().ToString('N'))
$runtime = Join-Path $stage 'wallpaper-runtime'
[IO.Directory]::CreateDirectory($runtime) | Out-Null
foreach ($name in 'LocalDesktop.exe','WebView2Loader.dll','WebView2-LICENSE.txt','WebView2-NOTICE.txt','LumeGlass.dll','LumeGlass.NOTICE','LumeIconHost.exe','LumeMinimizeHook64.dll','LumeMinimizeHost64.exe','ui','taskbar-runtime') {
    Copy-Item -LiteralPath (Join-Path $build $name) -Destination $stage -Recurse
}
& tar.exe -xf $bundle -C $runtime mpv.exe d3dcompiler_43.dll
if ($LASTEXITCODE) { throw 'Cannot extract the verified mpv archive.' }
Copy-Item -LiteralPath (Join-Path $build 'lume-mpv-stream.dll') -Destination $runtime
Copy-Item -LiteralPath (Join-Path $root 'LICENSE'),(Join-Path $root 'THIRD-PARTY.md'),(Join-Path $root 'PERSONAL.md') -Destination $stage
Copy-Item -LiteralPath (Join-Path $source 'licenses') -Destination $stage -Recurse
@("mpv Windows x64 portable build", $download, "SHA-256: $expected", 'https://github.com/mpv-player/mpv', 'https://github.com/shinchiro/mpv-winbuild-cmake') |
    Set-Content -Encoding UTF8 -LiteralPath (Join-Path $runtime 'SOURCE.txt')
Move-Item -LiteralPath $stage -Destination $Destination
Write-Output (Join-Path $Destination 'LocalDesktop.exe')
