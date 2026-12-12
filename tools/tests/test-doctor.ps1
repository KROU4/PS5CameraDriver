# Read-only smoke test for the Release CLI. Run with -ExpectNoDevice in CI.
param(
    [Parameter(Mandatory)][string]$Exe,
    [switch]$ExpectNoDevice
)

$ErrorActionPreference = 'Stop'
$Exe = (Resolve-Path -LiteralPath $Exe).ProviderPath

function Invoke-Check([string]$Command) {
    $start = [System.Diagnostics.ProcessStartInfo]::new($Exe, $Command)
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $process = [System.Diagnostics.Process]::Start($start)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        if (-not $process.WaitForExit(15000)) {
            try { $process.Kill() } catch [System.InvalidOperationException] {}
            throw "ps5cam-ctl $Command timed out"
        }
        [pscustomobject]@{
            ExitCode = $process.ExitCode
            StdOut = $stdout.GetAwaiter().GetResult()
            StdErr = $stderr.GetAwaiter().GetResult()
        }
    } finally {
        $process.Dispose()
    }
}

function Read-CameraSettings {
    $registry = [Microsoft.Win32.RegistryKey]::OpenBaseKey(
        [Microsoft.Win32.RegistryHive]::LocalMachine, [Microsoft.Win32.RegistryView]::Registry64)
    try {
        $snapshot = [ordered]@{}
        foreach ($path in @('SOFTWARE\PS5Camera', 'SOFTWARE\PS5Camera\Calibration', 'SOFTWARE\PS5Camera\Service')) {
            $key = $registry.OpenSubKey($path)
            $snapshot[$path] = $null
            if ($null -eq $key) { continue }
            try {
                $values = [ordered]@{}
                foreach ($name in ($key.GetValueNames() | Sort-Object)) {
                    $value = $key.GetValue($name, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
                    $values[$name] = @([string]$key.GetValueKind($name), $value)
                }
                $snapshot[$path] = $values
            } finally {
                $key.Dispose()
            }
        }
        ConvertTo-Json -InputObject $snapshot -Depth 6 -Compress
    } finally {
        $registry.Dispose()
    }
}

function Assert-Output($Result, [string]$Stream, [int[]]$ExitCodes, [string]$Expected) {
    if ($Result.ExitCode -notin $ExitCodes -or -not $Result.$Stream.Contains($Expected)) {
        throw "Expected exit code $($ExitCodes -join ' or ') and '$Expected' on $Stream; received code $($Result.ExitCode)"
    }
}

$before = Read-CameraSettings
$usage = 'usage: ps5cam-ctl doctor [--no-capture]'
Assert-Output (Invoke-Check 'doctor --help') StdOut @(0) $usage
Assert-Output (Invoke-Check 'doctor --unknown-doctor-option') StdErr @(1) $usage
$report = Invoke-Check 'doctor --no-capture'
Assert-Output $report StdOut @(0, 2) 'capture: skipped (--no-capture)'

$rateUsage = Invoke-Check 'dshow-rate 24'
Assert-Output $rateUsage StdErr @(2) 'Usage: ps5cam-ctl dshow-rate 30|60 [nv12|yuy2]'
if ($rateUsage.StdOut) { throw 'dshow-rate usage must leave stdout empty' }

if ($ExpectNoDevice) {
    Assert-Output $report StdOut @(2) 'camera device: not detected'
    Assert-Output (Invoke-Check 'doctor') StdOut @(2) 'capture: skipped (PS5 Camera video interface unavailable)'

    $rate = Invoke-Check 'dshow-rate 60 nv12'
    Assert-Output $rate StdErr @(1) 'PS5 Camera was not found in DirectShow.'
    if ($rate.StdOut) { throw 'dshow-rate must leave stdout empty when no camera is available' }
}

if ($before -cne (Read-CameraSettings)) { throw 'CLI changed camera settings' }
Write-Output "Camera diagnostics smoke passed (no-capture exit $($report.ExitCode), no-device checks: $ExpectNoDevice, settings unchanged)"
