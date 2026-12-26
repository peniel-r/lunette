# Compiles canvas.hlsl, the shaders of the tests and those of the examples with the newest dxc.exe of the Windows SDK.
# Only needed after a change of one of them
$ErrorActionPreference = 'Stop'
$root = "$PSScriptRoot\..\..\.."
$dxc = Get-Item "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\dxc.exe" |
    Sort-Object { [version]$_.Directory.Parent.Name } | Select-Object -Last 1
function Invoke-Compiler($kind, $entry, $from, $to) {
    & $dxc.FullName -nologo -WX -O3 -Qstrip_debug -Qstrip_reflect -I $PSScriptRoot -T "${kind}s_6_0" -E $entry -Fo $to $from
    if ($LASTEXITCODE -ne 0) { exit 1 }
}
foreach ($kind in 'vertex', 'pixel') {
    Invoke-Compiler $kind[0] "${kind}_main" "$PSScriptRoot\canvas.hlsl" "$PSScriptRoot\canvas_$kind.dxil"
}
foreach ($file in Get-Item "$root\tests\shaders\*.hlsl", "$root\examples\*\*.hlsl") {
    Invoke-Compiler 'p' 'main' $file.FullName ($file.FullName -replace 'hlsl$', 'dxil')
}
