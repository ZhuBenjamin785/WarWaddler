$ErrorActionPreference = 'Stop'
$framework = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319'
$references = @(
    'WPF\PresentationFramework.dll', 'WPF\PresentationCore.dll', 'WPF\WindowsBase.dll',
    'System.Xaml.dll', 'System.Net.Http.dll', 'System.Xml.dll', 'System.Xml.Linq.dll', 'System.Windows.Forms.dll'
) | ForEach-Object { '/reference:' + (Join-Path $framework $_) }
$windows = Split-Path $PSScriptRoot -Parent
$work = Join-Path ([IO.Path]::GetTempPath()) ('warwaddler-atlas-test-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
try {
    $runner = Join-Path $work 'AtlasTests.exe'
    $files = Get-ChildItem -LiteralPath $windows -Filter '*.cs' | ForEach-Object FullName
    & (Join-Path $framework 'csc.exe') /nologo /codepage:65001 /optimize+ /target:exe /main:SignalRoute.AtlasTests "/out:$runner" @references @files (Join-Path $PSScriptRoot 'AtlasTests.cs') (Join-Path $PSScriptRoot 'AtlasRouteTests.cs') (Join-Path $PSScriptRoot 'AtlasScanTests.cs')
    if ($LASTEXITCODE -ne 0) { throw 'Atlas test compilation failed.' }
    & $runner $work
    if ($LASTEXITCODE -ne 0) { throw 'Atlas tests failed.' }
}
finally {
    $resolved = [IO.Path]::GetFullPath($work)
    $parent = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\') + '\warwaddler-atlas-test-'
    if ($resolved.StartsWith($parent, [StringComparison]::OrdinalIgnoreCase)) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}

