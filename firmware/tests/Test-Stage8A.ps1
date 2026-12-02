param(
    [string]$Compiler = 'g++'
)

$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot '../src'
$tests = Join-Path ([IO.Path]::GetTempPath()) ('warwaddler-tests-' + [Guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $tests
$units = @('AdaptiveEvidence', 'AutonomousController', 'BanditStatistics', 'BrainCodec', 'BrainStorage', 'EnvironmentalTelemetry',
    'EnvironmentContext', 'FailureEvidence', 'EvaluationCsv', 'LearningCsv', 'LearningEngine', 'LiveLearning',
    'PerformanceEvaluator', 'ShadowAdvisor', 'ShadowCsv', 'AutonomousCsv', 'OperatingProfile', 'Movement')
$units = $units | ForEach-Object { Join-Path $source "$_.cpp" }

foreach ($test in (Get-ChildItem -LiteralPath $PSScriptRoot -Filter '*Tests.cpp')) {
    $binary = Join-Path $tests ($test.BaseName + '.exe')
    $inputs = $units
    $options = @()
    if ($test.BaseName -in @('AdaptiveMemoryTests', 'BanditStatisticsTests', 'Stage8GIntegrationTests')) { $options += '-O2' }
    if ($test.BaseName -eq 'RadioPolicyTests') {
        $inputs = @('-I', (Join-Path $PSScriptRoot 'stubs'), (Join-Path $source 'RadioPolicy.cpp'))
    }
    if ($test.BaseName -eq 'SignalOverflowTests') {
        $options += '-O2'
        $inputs = @(Join-Path $source 'SignalOverflow.cpp')
    }
    if ($test.BaseName -in @('WaddleLifeTests','PowerModeTests')) {
        $options += '-O2'
        $inputs = @('-I', (Join-Path $PSScriptRoot 'stubs')) + $units +
            (@('DuckCalendar', 'WaddleLife', 'WaddleMood', 'WaddleLifeStore', 'SurveyClock', 'DeviceSettings', 'RouteTrack') |
             ForEach-Object { Join-Path $source "$_.cpp" })
    }
    & $Compiler -std=c++11 -DWADDLEBRAIN_NATIVE_TESTS -Wall -Wextra -Werror @options -I $source $test.FullName @inputs -o $binary
    if ($LASTEXITCODE -ne 0) { throw "Could not compile $($test.Name)." }
    & $binary
    if ($LASTEXITCODE -ne 0) { throw "$($test.Name) failed." }
    if ($test.BaseName -eq 'RadioPolicyTests') { Write-Output 'PASS: passive scans forwarded; active scans, missing parameters, and Wi-Fi association refused.' }
}
Write-Output "Firmware tests passed. Test executables: $tests"
