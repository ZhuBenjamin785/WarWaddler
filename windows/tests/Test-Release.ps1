[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)] [string]$ReleaseDirectory,
    [switch]$InstallerLifecycle,
    [string]$InnoCompiler,
    [string]$PreviousReleaseDirectory
)
$ErrorActionPreference = 'Stop'
$testId = [Guid]::NewGuid().ToString('N')
$work = Join-Path ([IO.Path]::GetTempPath()) "warwaddler-release-test-$testId"
$project = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$release = (Resolve-Path -LiteralPath $ReleaseDirectory).Path
$portable = Join-Path $release 'portable'
$program = Join-Path $work 'Installed WarWaddler'
$startGroup = 'WarWaddler'
$shortcut = Join-Path ([Environment]::GetFolderPath('Programs')) "$startGroup\WarWaddler.lnk"
$desktop = Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) 'WarWaddler.lnk'
$installed = 'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{F3FEF78C-9179-4FA0-B81A-38D294CB07C4}_is1'
$oldData = $env:WARWADDLER_DATA_DIR
$oldLegacy = $env:WARWADDLER_LEGACY_DATA_DIR
$ownsInstallation = $false
$validated = $false

function Require([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw $Message }
}
function File-Hash([string]$Path) { return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash }

function Run-Setup([string]$Exe, [string[]]$Extra) {
    $entryLog = Join-Path $work ('setup-' + [Guid]::NewGuid().ToString('N') + '.log')
    $parameters = @('/SP-', '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', ('/LOG="' + $entryLog + '"')) + $Extra
    $run = Start-Process -FilePath $Exe -ArgumentList $parameters -PassThru -Wait -WindowStyle Hidden
    return $run.ExitCode
}

function Wait-ForWarWaddler([Diagnostics.Process]$Process) {
    try {
        $null = $Process.Handle
        for ($attempt = 0; $attempt -lt 60; ++$attempt) {
            $Process.Refresh()
            if ($Process.HasExited) { throw "WarWaddler exited during startup ($($Process.ExitCode))." }
            if ($Process.MainWindowTitle -eq 'WarWaddler') {
                Start-Sleep -Milliseconds 750
                Require $Process.CloseMainWindow() 'The main window could not be closed.'
                Require $Process.WaitForExit(10000) 'The test app did not shut down.'
                $code = $Process.ExitCode
                Require ($code -eq 0) "The app returned exit code '$code'."
                return
            }
            Start-Sleep -Milliseconds 250
        }
        throw 'The WarWaddler window did not appear.'
    }
    finally {
        if (!$Process.HasExited) { $Process.Kill(); $Process.WaitForExit() }
        $Process.Dispose()
    }
}

function Launch-Application([string]$Exe) {
    $start = New-Object Diagnostics.ProcessStartInfo
    $start.FileName = $Exe
    $start.WorkingDirectory = $work
    $start.UseShellExecute = $false
    $start.WindowStyle = [Diagnostics.ProcessWindowStyle]::Hidden
    $start.EnvironmentVariables['PLATFORMIO_CORE_DIR'] = (Join-Path $work 'PlatformIO absent')
    $start.EnvironmentVariables['PATH'] = (Join-Path $env:SystemRoot 'System32') + ';' + $env:SystemRoot
    $start.EnvironmentVariables.Remove('PYTHONPATH')
    Wait-ForWarWaddler ([Diagnostics.Process]::Start($start))
}

function Open-StartShortcut {
    $shell = New-Object -ComObject WScript.Shell
    $entry = $shell.CreateShortcut($shortcut)
    $target = Join-Path $program 'WarWaddler.exe'
    Require ($entry.TargetPath -eq $target -and $entry.WorkingDirectory -eq $program) 'Start menu shortcut has an unexpected target or working directory.'
    $since = [DateTime]::Now
    $launched = Start-Process -FilePath $shortcut -WindowStyle Hidden -PassThru
    if ($launched -and $launched.Path -eq $target) { Wait-ForWarWaddler $launched; return }
    for ($attempt = 0; $attempt -lt 40; ++$attempt) {
        $process = Get-Process WarWaddler -ErrorAction SilentlyContinue | Where-Object {
            $_.Path -eq $target -and $_.StartTime -ge $since.AddSeconds(-1)
        } | Select-Object -First 1
        if ($process) { Wait-ForWarWaddler $process; return }
        Start-Sleep -Milliseconds 250
    }
    throw 'The Start menu shortcut did not launch WarWaddler.'
}

function Confirm-UserFiles {
    foreach ($file in $protected.Keys) {
        Require ((Test-Path -LiteralPath $file -PathType Leaf) -and (File-Hash $file) -eq $protected[$file]) "User data changed or disappeared: $file"
    }
}

New-Item -ItemType Directory -Path $work | Out-Null
try {
    $env:WARWADDLER_DATA_DIR = Join-Path $work 'User Data'
    $env:WARWADDLER_LEGACY_DATA_DIR = Join-Path $work 'Legacy Data'
    $fixturePaths = @(
        'Recordings/R0000001.CSV',
        'Intelligence/Originals/test-brain/original.bin',
        'Intelligence/Restore backups/backup/brain.bin',
        'Duck Profiles/retained.wdl',
        'Logs/WarWaddler.log'
    )
    $protected = @{}
    foreach ($relative in $fixturePaths) {
        $path = Join-Path $env:WARWADDLER_DATA_DIR $relative
        New-Item -ItemType Directory -Force -Path (Split-Path $path -Parent) | Out-Null
        if ($relative.StartsWith('Recordings/')) {
            @('elapsed_ms,latitude,longitude,network_id,channel,rssi_dbm,radio',
              '100,12.3,45.6,1111111111111111,1,-55,wifi') | Set-Content -LiteralPath $path -Encoding ASCII
        }
        else { "release preservation fixture $relative" | Set-Content -LiteralPath $path }
        $protected[$path] = File-Hash $path
    }
    $settingsFile = Join-Path $env:WARWADDLER_DATA_DIR 'Settings.xml'
    '<viewer basemap="false" gpsOnly="true" gpsGapSeconds="29"/>' | Set-Content -LiteralPath $settingsFile

    foreach ($line in Get-Content -LiteralPath (Join-Path $release 'SHA256SUMS.txt')) {
        Require ($line -match '^([a-f0-9]{64})  (.+)$') "Invalid checksum entry $line"
        $digest = $Matches[1]
        $file = Join-Path $release $Matches[2]
        Require ((File-Hash $file) -eq $digest) "Checksum mismatch for $file"
    }
    $zip = @(Get-ChildItem -LiteralPath $release -Filter '*-portable.zip' -File)
    Require ($zip.Count -eq 1) 'Expected one portable archive.'
    $expanded = Join-Path $work 'Extracted Portable Release'
    Expand-Archive -LiteralPath $zip[0].FullName -DestinationPath $expanded
    $app = Join-Path $expanded 'WarWaddler.exe'
    Require ((File-Hash $app) -eq (File-Hash (Join-Path $portable 'WarWaddler.exe'))) 'Portable archive app bytes differ from staging.'
    $resources = [Reflection.Assembly]::ReflectionOnlyLoad([IO.File]::ReadAllBytes($app)).GetManifestResourceNames()
    Require (@(Compare-Object @('SignalRoute.AppIcon', 'SignalRoute.DuckSprite') @($resources)).Count -eq 0) 'Unexpected data embedded in the Windows app.'
    foreach ($entry in Get-ChildItem -LiteralPath $expanded -File -Recurse -Force) {
        $relative = $entry.FullName.Substring($expanded.Length + 1).Replace('\', '/')
        Require ($relative -notmatch '(?i)(^|/)(Recordings|Intelligence|Duck Profiles|WaddleBrain|WaddleLife|MapCache|TileCache|Diagnostics|Logs|Settings\.xml)(/|$)' -and
            $entry.Extension -notin @('.csv', '.gpx', '.wdl', '.wdbr', '.sqlite', '.sqlite3', '.db', '.log', '.jsonl')) "User data in portable archive: $relative"
    }
    $exeInfo = (Get-Item -LiteralPath $app).VersionInfo
    $expectedVersion = ([xml](Get-Content -LiteralPath (Join-Path $project 'windows/ReleaseVersion.xml') -Raw)).warwaddler.application
    Require ($exeInfo.ProductName -eq 'WarWaddler' -and $exeInfo.ProductVersion -eq $expectedVersion) 'Windows executable metadata did not match release.'
    Add-Type -AssemblyName System.Drawing
    $icon = [Drawing.Icon]::ExtractAssociatedIcon($app)
    Require ($null -ne $icon -and $icon.Width -gt 0) 'Executable icon missing.'
    $icon.Dispose()

    if (!('SignalRoute.FirmwareImage' -as [type])) { Add-Type -Path (Join-Path $project 'windows/FirmwareFlash.cs') }
    $usb = [SignalRoute.FirmwareImage]::Find($expanded)
    Require ($usb -eq (Join-Path $expanded 'firmware/WarWaddler-CardputerADV-usb.bin')) 'Bundled firmware was not discovered.'
    $appImage = Join-Path $expanded 'firmware/WarWaddler-CardputerADV-app.bin'
    [SignalRoute.FirmwareImage]::ValidatePair($usb, $appImage)
    $tool = Join-Path $expanded 'tools/esptool/esptool.exe'
    $result = & $tool version
    Require ($LASTEXITCODE -eq 0 -and "$result" -match 'esptool v5\.') 'The shipped flasher could not run offline.'
    $help = & $tool --chip esp32s3 --no-stub write-flash --help
    Require ($LASTEXITCODE -eq 0 -and "$help" -match '--no-compress' -and "$help" -match '--flash-size') 'Flasher arguments are unsupported.'
    Write-Output "Verified release checksums, icon, version, firmware layout and $result."

    $preservationRoot = $env:WARWADDLER_DATA_DIR
    try {
        $env:WARWADDLER_DATA_DIR = Join-Path $work 'Fresh User Data'
        Launch-Application $app
        Require (!(Test-Path -LiteralPath (Join-Path $env:WARWADDLER_DATA_DIR 'Recordings'))) 'A fresh launch created a recording library.'
    }
    finally { $env:WARWADDLER_DATA_DIR = $preservationRoot }

    Launch-Application $app
    $settings = ([xml](Get-Content -LiteralPath $settingsFile -Raw)).viewer
    Require ($settings.basemap -eq 'false' -and $settings.gpsOnly -eq 'true' -and $settings.gpsGapSeconds -eq '29') 'Viewer preferences did not persist.'
    $protected[$settingsFile] = File-Hash $settingsFile
    Confirm-UserFiles
    Write-Output 'Portable app launched from an unrelated working directory and kept local data.'

    if ($InstallerLifecycle) {
        Require (!(Test-Path -LiteralPath $installed)) 'WarWaddler is already installed for this user. Validate in a disposable Windows account.'
        Require (!(Test-Path -LiteralPath $shortcut)) 'The test Start menu shortcut already exists.'
        Require (!(Test-Path -LiteralPath $desktop)) 'A desktop shortcut named WarWaddler already exists. Validate in a disposable Windows account.'
        $setup = Join-Path $release 'WarWaddler-Setup.exe'
        $reject = Run-Setup $setup @(('/DIR="' + $env:WARWADDLER_DATA_DIR + '"'), ('/GROUP="' + $startGroup + '"'), '/TASKS=')
        Require ($reject -ne 0 -and !(Test-Path -LiteralPath $installed)) 'Installer accepted a user data directory as its application directory.'
        if ($PreviousReleaseDirectory) {
            $previousRelease = (Resolve-Path -LiteralPath $PreviousReleaseDirectory).Path
            $oldSetup = Join-Path $previousRelease 'WarWaddler-Setup.exe'
            Require (Test-Path -LiteralPath $oldSetup -PathType Leaf) 'The earlier release is missing its installer.'
            $baselineVersion = (Get-Item -LiteralPath (Join-Path $previousRelease 'portable/WarWaddler.exe')).VersionInfo.ProductVersion
            Require ($baselineVersion -match '^\d+\.\d+\.\d+$' -and [version]$baselineVersion -lt [version]$expectedVersion) 'The supplied release must be an earlier WarWaddler version.'
        } else {
            Require ([bool]($InnoCompiler -and (Test-Path -LiteralPath $InnoCompiler))) 'Supply an earlier release or pass -InnoCompiler with the path to ISCC.exe.'
            $prior = Join-Path $work 'Old Payload'
            Copy-Item -LiteralPath $portable -Destination $prior -Recurse
            $baseline = Join-Path $work 'baseline.xml'
            $baselineVersion = '1.0.9'
            '<warwaddler application="1.0.9"/>' | Set-Content -LiteralPath $baseline
            & (Join-Path $project 'windows/Build.ps1') -OutputPath (Join-Path $prior 'WarWaddler.exe') -VersionFile $baseline
            & $InnoCompiler '/Qp' "/DAppVersion=$baselineVersion" "/DPayload=$prior" "/O$work" (Join-Path $project 'windows/installer/WarWaddler.iss')
            Require ($LASTEXITCODE -eq 0) 'Could not compile the upgrade baseline.'
            $oldSetup = Join-Path $work 'WarWaddler-Setup.exe'
        }
        $ownsInstallation = $true
        $oldResult = Run-Setup $oldSetup @(('/DIR="' + $program + '"'), ('/GROUP="' + $startGroup + '"'), '/TASKS=desktopicon')
        Require ($oldResult -eq 0) "Baseline setup failed ($oldResult)."
        $first = Get-ItemProperty -LiteralPath $installed
        Require ($first.DisplayVersion -eq $baselineVersion -and $first.DisplayName -eq 'WarWaddler') 'Baseline did not register in Installed Apps.'
        Require (Test-Path -LiteralPath $shortcut) "Start menu shortcut missing at $shortcut."
        Require (Test-Path -LiteralPath $desktop) "Optional desktop shortcut missing at $desktop."
        Confirm-UserFiles

        $upgraded = Run-Setup $setup @()
        Require ($upgraded -eq 0) "Upgrade setup failed ($upgraded)."
        $record = Get-ItemProperty -LiteralPath $installed
        Require ($record.DisplayVersion -eq $expectedVersion -and $record.InstallLocation.TrimEnd('\') -eq $program) 'Upgrade did not reuse the custom location and registration.'
        Require ((File-Hash (Join-Path $program 'WarWaddler.exe')) -eq (File-Hash $app)) 'Upgrade did not install the release app.'
        Require ((File-Hash (Join-Path $program 'tools/esptool/esptool.exe')) -eq (File-Hash $tool)) 'Installed flasher differs from the portable package.'
        [SignalRoute.FirmwareImage]::ValidatePair((Join-Path $program 'firmware/WarWaddler-CardputerADV-usb.bin'),
            (Join-Path $program 'firmware/WarWaddler-CardputerADV-app.bin'))
        Confirm-UserFiles
        Open-StartShortcut
        Confirm-UserFiles

        $uninstaller = Join-Path $program 'unins000.exe'
        $removed = Run-Setup $uninstaller @()
        Require ($removed -eq 0 -and !(Test-Path -LiteralPath $installed) -and !(Test-Path -LiteralPath $shortcut) -and
            !(Test-Path -LiteralPath $desktop) -and !(Test-Path -LiteralPath (Join-Path $program 'WarWaddler.exe'))) 'Uninstallation did not remove installed app artifacts.'
        Confirm-UserFiles
        $ownsInstallation = $false
        Write-Output 'Per-user install, custom directory, both shortcuts, Installed Apps, upgrade and uninstall passed. User data hashes matched.'
    }
    $validated = $true
}
finally {
    if ($ownsInstallation) {
        $registered = Get-ItemProperty -LiteralPath $installed -ErrorAction SilentlyContinue
        $uninstaller = Join-Path $program 'unins000.exe'
        if ($registered -and $registered.InstallLocation.TrimEnd('\') -eq $program -and (Test-Path -LiteralPath $uninstaller)) {
            try { $null = Run-Setup $uninstaller @() } catch { Write-Warning $_.Exception.Message }
        }
    }
    $env:WARWADDLER_DATA_DIR = $oldData
    $env:WARWADDLER_LEGACY_DATA_DIR = $oldLegacy
    $absolute = [IO.Path]::GetFullPath($work)
    $tempPrefix = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\') + '\warwaddler-release-test-'
    if ($validated -and !(Test-Path -LiteralPath $installed) -and $absolute.StartsWith($tempPrefix, [StringComparison]::OrdinalIgnoreCase)) {
        Remove-Item -LiteralPath $absolute -Recurse -Force
    }
    elseif (!$validated) { Write-Output "Validation workspace preserved at $absolute." }
}
