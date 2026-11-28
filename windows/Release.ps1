[CmdletBinding()]
param(
    [string]$OutputRoot,
    [string]$FirmwareDirectory,
    [switch]$BuildFirmware,
    [string]$PlatformIO,
    [string]$InnoCompiler,
    [string]$ToolsDirectory,
    [switch]$DownloadTools,
    [switch]$PortableOnly
)
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
if (!$OutputRoot) { $OutputRoot = Join-Path $project 'dist' }
$OutputRoot = [IO.Path]::GetFullPath($OutputRoot)
if (!$ToolsDirectory) { $ToolsDirectory = Join-Path $OutputRoot '.build-tools' }
$ToolsDirectory = [IO.Path]::GetFullPath($ToolsDirectory)
$versionFile = Join-Path $PSScriptRoot 'ReleaseVersion.xml'
$versions = ([xml](Get-Content -LiteralPath $versionFile -Raw)).warwaddler
$appVersion = $versions.application
$firmwareVersion = $versions.firmware.version
$environment = $versions.firmware.target
$toolVersion = $versions.esptool.version
$installerVersion = $versions.inno.version
foreach ($version in @($appVersion, $firmwareVersion, $toolVersion, $installerVersion)) {
    if ($version -notmatch '^\d+\.\d+\.\d+$') { throw "Invalid version in $versionFile." }
}
if ($environment -ne 'cardputer-adv') { throw 'This release targets the Cardputer ADV.' }
$release = Join-Path $OutputRoot $appVersion
if (Test-Path -LiteralPath $release) { throw "Release already exists at $release. Use a new output location or advance the application version." }

function Confirm-Hash([string]$Path, [string]$Expected) {
    $actual = (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash
    if ($actual -ne $Expected) { throw "SHA-256 mismatch for $Path. Expected $Expected. Found $actual." }
}

function Find-Download([string]$Name, [string]$Uri, [string]$Hash) {
    $path = Join-Path $ToolsDirectory $Name
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) {
        if (!$DownloadTools) { throw "Supply $Name in $ToolsDirectory or rerun with -DownloadTools to retrieve it from its publisher." }
        New-Item -ItemType Directory -Path $ToolsDirectory -Force | Out-Null
        $partial = $path + '.' + [Guid]::NewGuid().ToString('N') + '.download'
        try {
            Invoke-WebRequest -Uri $Uri -UseBasicParsing -OutFile $partial
            Confirm-Hash $partial $Hash
            [IO.File]::Move($partial, $path)
        }
        finally { if (Test-Path -LiteralPath $partial) { Remove-Item -LiteralPath $partial } }
    }
    Confirm-Hash $path $Hash
    return $path
}

function Find-Compiler {
    if ($InnoCompiler) { return (Resolve-Path -LiteralPath $InnoCompiler).Path }
    $portableFolder = Join-Path $ToolsDirectory "Inno Setup $installerVersion"
    $portable = Join-Path $portableFolder 'ISCC.exe'
    if (Test-Path -LiteralPath $portable -PathType Leaf) { return $portable }
    $onPath = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    foreach ($folder in @(${env:ProgramFiles(x86)}, $env:ProgramFiles, (Join-Path $env:LOCALAPPDATA 'Programs'))) {
        if (!$folder) { continue }
        $candidate = Join-Path $folder 'Inno Setup 6\ISCC.exe'
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { return $candidate }
    }
    if (!$DownloadTools) { return $null }
    $tag = 'is-' + $installerVersion.Replace('.', '_')
    $name = "innosetup-$installerVersion.exe"
    $vendorSetup = Find-Download $name "https://github.com/jrsoftware/issrc/releases/download/$tag/$name" $versions.inno.installerSha256
    $process = Start-Process -FilePath $vendorSetup -WindowStyle Hidden -Wait -PassThru -ArgumentList @(
        '/PORTABLE=1', '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', ('/DIR="' + $portableFolder + '"')
    )
    if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $portable -PathType Leaf)) {
        throw "Could not extract portable Inno Setup ($($process.ExitCode)). Pass -InnoCompiler with the path to ISCC.exe."
    }
    return $portable
}

$firmwareProject = Join-Path $project 'firmware'
$pioOutput = Join-Path $firmwareProject ".pio/build/$environment"
if ($BuildFirmware) {
    if ($FirmwareDirectory) { throw 'Choose either -BuildFirmware or -FirmwareDirectory.' }
    if (!$PlatformIO) {
        $onPath = Get-Command pio -ErrorAction SilentlyContinue
        if ($onPath) { $PlatformIO = $onPath.Source }
        else {
            $core = $env:PLATFORMIO_CORE_DIR
            if (!$core) { $core = Join-Path ([Environment]::GetFolderPath('UserProfile')) '.platformio' }
            $PlatformIO = Join-Path $core 'penv/Scripts/pio.exe'
        }
    }
    if (!(Test-Path -LiteralPath $PlatformIO -PathType Leaf)) {
        throw 'Install PlatformIO for development or supply -FirmwareDirectory with the pinned firmware pair.'
    }
    & $PlatformIO run --project-dir $firmwareProject --environment $environment --target flash_images
    if ($LASTEXITCODE -ne 0) { throw 'Firmware build failed.' }
    $FirmwareDirectory = $pioOutput
}
if (!$FirmwareDirectory) {
    $candidates = @(
        (Join-Path $project 'app/firmware'),
        (Join-Path $project "dist/$appVersion/portable/firmware"),
        $pioOutput
    )
    $FirmwareDirectory = $candidates | Where-Object {
        (Test-Path -LiteralPath (Join-Path $_ 'WarWaddler-CardputerADV-usb.bin') -PathType Leaf) -and
        (Test-Path -LiteralPath (Join-Path $_ 'WarWaddler-CardputerADV-app.bin') -PathType Leaf)
    } | Select-Object -First 1
    if (!$FirmwareDirectory) { $FirmwareDirectory = $pioOutput }
}
$usb = Join-Path $FirmwareDirectory 'WarWaddler-CardputerADV-usb.bin'
$app = Join-Path $FirmwareDirectory 'WarWaddler-CardputerADV-app.bin'
foreach ($file in @($usb, $app)) {
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing $file. Use -BuildFirmware or supply -FirmwareDirectory." }
}
if (!$BuildFirmware) {
    Confirm-Hash $usb $versions.firmware.usbSha256
    Confirm-Hash $app $versions.firmware.appSha256
}
if (!('SignalRoute.FirmwareImage' -as [type])) {
    Add-Type -Path (Join-Path $PSScriptRoot 'FirmwareFlash.cs')
}
[SignalRoute.FirmwareImage]::ValidatePair($usb, $app)
$usbHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $usb).Hash.ToLowerInvariant()
$appHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $app).Hash.ToLowerInvariant()

$name = "esptool-v$toolVersion-windows-amd64.zip"
$toolZip = Find-Download $name "https://github.com/espressif/esptool/releases/download/v$toolVersion/$name" $versions.esptool.windowsSha256
$name = "esptool-v$toolVersion-source.tar.gz"
$toolSource = Find-Download $name "https://codeload.github.com/espressif/esptool/tar.gz/refs/tags/v$toolVersion" $versions.esptool.sourceSha256

$portable = Join-Path $release 'portable'
$tools = Join-Path $portable 'tools/esptool'
$firmware = Join-Path $portable 'firmware'
New-Item -ItemType Directory -Force -Path $tools, $firmware | Out-Null
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::OpenRead($toolZip)
try {
    # The other vendor tools are not used by WarWaddler.
    foreach ($file in @('esptool.exe', 'LICENSE', 'README.md')) {
        $entry = $archive.GetEntry("esptool-windows-amd64/$file")
        if (!$entry) { throw "Espressif archive does not contain $file." }
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $tools $file))
    }
}
finally { $archive.Dispose() }
Copy-Item -LiteralPath $toolSource -Destination $tools
Copy-Item -LiteralPath $usb, $app -Destination $firmware
Confirm-Hash (Join-Path $firmware (Split-Path -Leaf $usb)) $usbHash
Confirm-Hash (Join-Path $firmware (Split-Path -Leaf $app)) $appHash

$origin = if ($BuildFirmware) { 'built from project source' } else { 'SHA-256 pinned release images' }
@"
<?xml version="1.0" encoding="utf-8"?>
<firmware version="$firmwareVersion" target="$environment" origin="$origin" usbSha256="$usbHash" appSha256="$appHash" />
"@ | Set-Content -LiteralPath (Join-Path $firmware 'release.xml') -Encoding UTF8
$firmwareSource = Join-Path $firmware "WarWaddler-firmware-$firmwareVersion-source.zip"
Compress-Archive -LiteralPath (Join-Path $firmwareProject 'src'), (Join-Path $firmwareProject 'platformio.ini'), (Join-Path $firmwareProject 'package_firmware.py') -DestinationPath $firmwareSource
Copy-Item -LiteralPath (Join-Path $project 'README.md') -Destination $portable
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Third-party.txt') -Destination $portable

& (Join-Path $PSScriptRoot 'Build.ps1') -OutputPath (Join-Path $portable 'WarWaddler.exe') -VersionFile $versionFile
$portableZip = Join-Path $release "WarWaddler-$appVersion-win-x64-portable.zip"
[IO.Compression.ZipFile]::CreateFromDirectory($portable, $portableZip, [IO.Compression.CompressionLevel]::Optimal, $false)

$products = @($portableZip)
$compiler = if (!$PortableOnly) { Find-Compiler } else { $null }
if ($compiler) {
    $installer = Join-Path $release 'WarWaddler-Setup.exe'
    & $compiler "/DAppVersion=$appVersion" "/DPayload=$portable" "/O$release" (Join-Path $PSScriptRoot 'installer/WarWaddler.iss')
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $installer -PathType Leaf)) { throw 'Inno Setup did not produce the installer.' }
    $versioned = Join-Path $release "WarWaddler-$appVersion-Setup.exe"
    Copy-Item -LiteralPath $installer -Destination $versioned
    $products += $installer, $versioned
}
$checksums = $products + @(Get-ChildItem -LiteralPath $portable -File -Recurse | Select-Object -ExpandProperty FullName)
$checksums | Sort-Object | ForEach-Object {
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $_).Hash.ToLowerInvariant()
    $relative = $_.Substring($release.Length + 1).Replace('\', '/')
    "$hash  $relative"
} | Set-Content -LiteralPath (Join-Path $release 'SHA256SUMS.txt') -Encoding ASCII
if (!$compiler -and !$PortableOnly) {
    throw "The portable release is ready at $release. An Inno Setup compiler is needed for the installer. Pass -InnoCompiler or use -DownloadTools with a new output root."
}
Write-Output "Release ready in $release"
