# Compiles canvas.hlsl with the newest dxc.exe of the Windows SDK. Only needed after a change of the shaders
$ErrorActionPreference = 'Stop'
$dxc = Get-Item "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\dxc.exe" |
    Sort-Object { [version]$_.Directory.Parent.Name } | Select-Object -Last 1
foreach ($kind in 'vertex', 'pixel') {
    & $dxc.FullName -nologo -WX -O3 -Qstrip_debug -Qstrip_reflect -T "$($kind[0])s_6_0" -E "${kind}_main" `
        -Fo "$PSScriptRoot\canvas_$kind.dxil" "$PSScriptRoot\canvas.hlsl"
    if ($LASTEXITCODE -ne 0) { exit 1 }
}
