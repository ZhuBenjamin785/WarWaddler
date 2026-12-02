param([string]$OutputPath, [string]$VersionFile = (Join-Path $PSScriptRoot 'ReleaseVersion.xml'))

$ErrorActionPreference = 'Stop'
$framework = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319'
$compiler = Join-Path $framework 'csc.exe'
if (-not (Test-Path -LiteralPath $compiler)) {
    throw 'The 64-bit .NET Framework 4.8 compiler is required to build WarWaddler.'
}
$references = @(
    'WPF\PresentationFramework.dll', 'WPF\PresentationCore.dll', 'WPF\WindowsBase.dll',
    'System.Xaml.dll', 'System.Net.Http.dll', 'System.Xml.dll', 'System.Xml.Linq.dll', 'System.Windows.Forms.dll'
) | ForEach-Object { '/reference:' + (Join-Path $framework $_) }
$files = Get-ChildItem -LiteralPath $PSScriptRoot -Filter '*.cs' | ForEach-Object FullName
$demo = Join-Path $PSScriptRoot 'demo.csv'
$icon = Join-Path $PSScriptRoot 'WarWaddler.ico'
$root = Split-Path $PSScriptRoot -Parent
$duck = Join-Path $root 'firmware\src\DuckSprite.inc'
$output = if ($OutputPath) { [IO.Path]::GetFullPath($OutputPath) } else { Join-Path $root 'WarWaddler.exe' }
$version = ([xml](Get-Content -LiteralPath $VersionFile -Raw)).warwaddler.application
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'The application version must have three numeric parts.' }
$assemblyInfo = Join-Path ([IO.Path]::GetTempPath()) ("WarWaddlerAssembly-" + [Guid]::NewGuid().ToString('N') + '.cs')
try {
    @"
using System.Reflection;
[assembly: AssemblyTitle("WarWaddler")]
[assembly: AssemblyDescription("WarWaddler for Cardputer ADV")]
[assembly: AssemblyCompany("WarWaddler")]
[assembly: AssemblyProduct("WarWaddler")]
[assembly: AssemblyVersion("$version.0")]
[assembly: AssemblyFileVersion("$version.0")]
[assembly: AssemblyInformationalVersion("$version")]
"@ | Set-Content -LiteralPath $assemblyInfo -Encoding UTF8
    $manifest = Join-Path $PSScriptRoot 'WarWaddler.manifest'
    & $compiler /nologo /target:winexe /platform:x64 /optimize+ /codepage:65001 "/out:$output" "/win32icon:$icon" "/win32manifest:$manifest" @references "/resource:$icon,SignalRoute.AppIcon" "/resource:$demo,SignalRoute.Demo.csv" "/resource:$duck,SignalRoute.DuckSprite" @files $assemblyInfo
    if ($LASTEXITCODE -ne 0) { throw 'WarWaddler compilation failed.' }
}
finally { Remove-Item -LiteralPath $assemblyInfo -ErrorAction SilentlyContinue }
Write-Output $output
