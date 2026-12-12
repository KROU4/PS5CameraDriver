# Checks generated winget manifests against the release MSI files without installing them.
param(
    [Parameter(Mandatory)][string]$Dist,
    [Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version
)

$ErrorActionPreference = 'Stop'
$Dist = (Resolve-Path -LiteralPath $Dist).ProviderPath
$id = 'KROU4.PS5CameraDriver'
$repo = 'https://github.com/KROU4/PS5CameraDriver'
$folder = Join-Path $Dist "winget/manifests/k/KROU4/PS5CameraDriver/$Version"
$failures = [System.Collections.Generic.List[string]]::new()

function Check([string]$Field, [string]$Actual, [string]$Expected) {
    if ($Actual -cne $Expected) { $failures.Add("$Field expected '$Expected', found '$Actual'") }
}

function Read-MsiProperties([string]$Path) {
    $installer = New-Object -ComObject WindowsInstaller.Installer
    $database = $view = $record = $null
    try {
        $database = $installer.GetType().InvokeMember('OpenDatabase', 'InvokeMethod', $null, $installer, @($Path, 0))
        $query = 'SELECT `Property`, `Value` FROM `Property`'
        $view = $database.GetType().InvokeMember('OpenView', 'InvokeMethod', $null, $database, @($query))
        $view.GetType().InvokeMember('Execute', 'InvokeMethod', $null, $view, $null) | Out-Null
        $properties = @{}
        while ($null -ne ($record = $view.GetType().InvokeMember('Fetch', 'InvokeMethod', $null, $view, $null))) {
            $name = $record.GetType().InvokeMember('StringData', 'GetProperty', $null, $record, 1)
            if ($name -in @('Manufacturer', 'ProductLanguage', 'ProductVersion', 'UpgradeCode')) {
                $properties[$name] = $record.GetType().InvokeMember('StringData', 'GetProperty', $null, $record, 2)
            }
            [void][Runtime.InteropServices.Marshal]::FinalReleaseComObject($record)
            $record = $null
        }
        $properties
    } finally {
        foreach ($object in $record, $view, $database, $installer) {
            if ($null -ne $object) { [void][Runtime.InteropServices.Marshal]::FinalReleaseComObject($object) }
        }
    }
}

# The generated YAML uses single-line scalars for the fields under test.
function Read-Scalar([string]$Yaml, [string]$Name) {
    $pattern = '(?m)^[ \t]*(?:-[ \t]+)?' + [regex]::Escape($Name) + ':[ \t]*(?<value>[^\r\n]*)'
    $found = [regex]::Matches($Yaml, $pattern)
    if ($found.Count -gt 1) { throw "Unexpected duplicate $Name in manifest" }
    if ($found.Count -eq 1) { $found[0].Groups['value'].Value.Trim().Trim([char[]]@("'", '"')) }
}

function Read-Manifest([string]$Suffix) {
    $filename = "$id$Suffix.yaml"
    $yaml = Get-Content -LiteralPath (Join-Path $folder $filename) -Raw -Encoding utf8
    Check "$filename PackageIdentifier" (Read-Scalar $yaml 'PackageIdentifier') $id
    Check "$filename PackageVersion" (Read-Scalar $yaml 'PackageVersion') $Version
    $yaml
}

$versionYaml = Read-Manifest ''
Check 'DefaultLocale' (Read-Scalar $versionYaml 'DefaultLocale') 'en-US'
$installerYaml = Read-Manifest '.installer'
$installerList = [regex]::Match($installerYaml, '(?ms)^Installers:[ \t]*\r?\n(?<body>.*?)(?=^\w[\w-]*:|\z)')
$entries = @([regex]::Split($installerList.Groups['body'].Value, '(?m)^[ \t]*-[ \t]+') | Where-Object { $_.Trim() })
Check 'installer count' $entries.Count 2
$upgrade = [string](Read-Scalar $installerYaml 'UpgradeCode')
$parsedUpgrade = [guid]::Empty
if (-not [guid]::TryParse($upgrade, [ref]$parsedUpgrade)) { $failures.Add('Installer UpgradeCode is not a GUID') }

foreach ($expected in @(
    @{ Locale = 'en-US'; Language = '1033'; File = 'PS5CameraDriver.msi' },
    @{ Locale = 'ru-RU'; Language = '1049'; File = 'PS5CameraDriver-ru.msi' }
)) {
    $locale = $expected.Locale
    $file = $expected.File
    $msiPath = Join-Path $Dist $file
    $msi = Read-MsiProperties $msiPath
    Check "$file ProductVersion" $msi.ProductVersion $Version
    Check "$file ProductLanguage" $msi.ProductLanguage $expected.Language
    Check "$file Manufacturer" $msi.Manufacturer 'PS5CameraDriver'
    Check "$locale UpgradeCode" $upgrade.ToUpperInvariant() ([string]$msi.UpgradeCode).ToUpperInvariant()

    $localeYaml = Read-Manifest ".locale.$locale"
    Check "$locale PackageLocale" (Read-Scalar $localeYaml 'PackageLocale') $locale
    Check "$locale Publisher" (Read-Scalar $localeYaml 'Publisher') $msi.Manufacturer
    if ($locale -eq 'en-US') {
        Check 'en-US PrivacyUrl' (Read-Scalar $localeYaml 'PrivacyUrl') "$repo/blob/v$Version/README.md#code-signing-policy"
    }

    $localeEntries = @($entries | Where-Object { (Read-Scalar $_ 'InstallerLocale') -ceq $locale })
    Check "$locale installer count" $localeEntries.Count 1
    if ($localeEntries.Count -eq 1) {
        Check "$locale InstallerUrl" (Read-Scalar $localeEntries[0] 'InstallerUrl') "$repo/releases/download/v$Version/$file"
        $hash = (Get-FileHash -LiteralPath $msiPath -Algorithm SHA256).Hash
        Check "$locale InstallerSha256" ([string](Read-Scalar $localeEntries[0] 'InstallerSha256')).ToUpperInvariant() $hash
    }
}

if ($failures.Count) { throw ($failures -join "`n") }
Write-Output "Verified winget $Version manifests against the en-US and ru-RU release MSIs."
