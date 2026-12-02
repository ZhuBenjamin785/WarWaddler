$ErrorActionPreference = 'Stop'
$framework = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319'
$compiler = Join-Path $framework 'csc.exe'
$windows = Split-Path $PSScriptRoot -Parent
$root = Split-Path $windows -Parent
$references = @(
    'WPF\PresentationFramework.dll', 'WPF\PresentationCore.dll', 'WPF\WindowsBase.dll',
    'System.Xaml.dll', 'System.Net.Http.dll', 'System.Xml.dll', 'System.Xml.Linq.dll', 'System.Windows.Forms.dll'
) | ForEach-Object { '/reference:' + (Join-Path $framework $_) }
$work = Join-Path ([IO.Path]::GetTempPath()) ('warwaddler-stage7-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
try {
    $runner = Join-Path $work 'IntelligenceTests.exe'
    $files = Get-ChildItem -LiteralPath $windows -Filter '*.cs' | ForEach-Object FullName
    $sprite = Join-Path $root 'firmware\src\DuckSprite.inc'
    & $compiler /nologo /optimize+ /codepage:65001 /target:exe /main:SignalRoute.IntelligenceTests "/out:$runner" @references "/resource:$sprite,SignalRoute.DuckSprite" @files (Join-Path $PSScriptRoot 'IntelligenceTests.cs') (Join-Path $PSScriptRoot 'CardputerImportTests.cs')
    if ($LASTEXITCODE -ne 0) { throw 'Stage 7 test compilation failed.' }
    & $runner $root $work
    if ($LASTEXITCODE -ne 0) { throw 'Stage 7 tests failed.' }
}
finally {
    $resolved = [IO.Path]::GetFullPath($work)
    $expected = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\') + '\warwaddler-stage7-'
    if ($resolved.StartsWith($expected, [StringComparison]::OrdinalIgnoreCase)) { Remove-Item -LiteralPath $resolved -Recurse -Force }
}
