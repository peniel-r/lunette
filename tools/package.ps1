<#
.SYNOPSIS
    Package a built lunette.exe as dist\lunette-<version>-windows-x86_64.zip (+ .sha256) and optionally
    install it. Called by build.ps1 -Release and -Install.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Exe,
    [string] $OutputDir = (Join-Path $PSScriptRoot '../dist'),
    [switch] $Install,
    [string] $InstallDir = (Join-Path $env:LOCALAPPDATA 'Programs\lunette'),
    [switch] $NoPath
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$project = Split-Path -Parent $PSScriptRoot

function Resolve-Absolute([string] $Path) {
    $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path).TrimEnd('\')
}

function Add-UserPath([string] $Directory, [string] $KeyName = 'Environment') {
    # The registry keeps entries such as %USERPROFILE%\bin intact; the .NET functions would expand them
    $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($KeyName, $true)
    try {
        $current = [string] $key.GetValue('Path', '', 'DoNotExpandEnvironmentNames')
        $entries = $current -split ';' | Where-Object { $_ }
        if (($entries | ForEach-Object { [Environment]::ExpandEnvironmentVariables($_).TrimEnd('\') }) -contains $Directory) { return }
        $key.SetValue('Path', (@($entries) + $Directory -join ';'), 'ExpandString')
    } finally { $key.Dispose() }
    [Environment]::SetEnvironmentVariable('LunettePathChanged', [NullString]::Value, 'User') # Stores nothing; tells running programs
    Write-Host "==> Added $Directory to the user PATH; open a new terminal to use it" -ForegroundColor Green
}

function Install-Files([string] $From, [string] $To) {
    # An app may hold something that is not saved, so its user has to close it
    $target = Join-Path $To 'lunette.exe'
    if (Get-Process lunette -ErrorAction Ignore | Where-Object Path -eq $target) {
        throw 'Apps are running with the installed Lunette. Close them and try again.'
    }
    New-Item -ItemType Directory $To -Force | Out-Null
    Copy-Item (Join-Path $From '*') $To -Recurse -Force
}

$version = [regex]::Match((Get-Content (Join-Path $project 'build.zig.zon') -Raw), '\.version\s*=\s*"([^"]+)"').Groups[1].Value
if (-not $version) { throw 'No version in build.zig.zon.' }
$built = & $Exe version
if ($built -ne "lunette $version") { throw "$Exe says '$built', and build.zig.zon $version." }
$OutputDir = Resolve-Absolute $OutputDir
$name = "lunette-$version-windows-x86_64"
$stage = Join-Path $OutputDir ('.stage-' + [guid]::NewGuid().ToString('N'))
$package = Join-Path $stage $name
try {
    # Only files that git knows: the folders of the examples may hold what somebody tried
    $files = git -C $project ls-files -- README.md LICENSE THIRD_PARTY_NOTICES.md DESIGN.md PLAN.md assets/lunette.svg docs/*.md docs/types.lua examples |
        Where-Object { $_ -notlike 'docs/superpowers/*' }
    if ($LASTEXITCODE -ne 0 -or -not $files) { throw 'git does not list the files.' }
    foreach ($file in $files) {
        $to = Join-Path $package $file
        New-Item -ItemType Directory (Split-Path $to) -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $project $file) $to
    }
    Copy-Item $Exe $package
    Set-Content (Join-Path $package 'VERSION') $version

    $zip = Join-Path $OutputDir "$name.zip"
    Compress-Archive -Path $package -DestinationPath $zip -Force
    "$((Get-FileHash $zip -Algorithm SHA256).Hash.ToLowerInvariant())  $name.zip" | Set-Content "$zip.sha256"
    Write-Host "==> Wrote $zip" -ForegroundColor Green

    if ($Install) {
        $InstallDir = Resolve-Absolute $InstallDir
        Install-Files $package $InstallDir
        if (-not $NoPath) { Add-UserPath $InstallDir }
        Write-Host "==> Installed to $InstallDir" -ForegroundColor Green
    }
} finally {
    Remove-Item $stage -Recurse -Force -ErrorAction Ignore
}
