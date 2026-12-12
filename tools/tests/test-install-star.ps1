param([string]$Installer = (Join-Path $PSScriptRoot '../../installer/install.ps1'))

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0

# Exercise the ZIP installer's prompt using its function definitions only. All other
# installer code stays unevaluated, and the browser boundary is replaced by a stub.
$tokens = $null
$errors = $null
$installerPath = (Resolve-Path -LiteralPath $Installer).ProviderPath
# The source uses UTF-8. Packaging adds the BOM required by Windows PowerShell.
$source = [IO.File]::ReadAllText($installerPath, [Text.Encoding]::UTF8)
$ast = [System.Management.Automation.Language.Parser]::ParseInput($source, $installerPath, [ref]$tokens, [ref]$errors)
if ($errors.Count -ne 0) { throw ($errors -join "`n") }
foreach ($name in 'T', 'Offer-GitHubStar') {
    $definition = $ast.Find({
        param($node)
        $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq $name
    }, $false)
    if (-not $definition) { throw "Installer function $name is missing" }
    . ([scriptblock]::Create($definition.Extent.Text))
}

$offerCalls = @($ast.FindAll({
    param($node)
    $node -is [System.Management.Automation.Language.CommandAst] -and $node.GetCommandName() -eq 'Offer-GitHubStar'
}, $true))
if ($offerCalls.Count -ne 1) { throw 'Expected one call to Offer-GitHubStar in the installer' }
$statements = $offerCalls[0].Parent.Parent.Statements
$index = $statements.IndexOf($offerCalls[0].Parent)
if ($index -lt 0 -or $index + 1 -ge $statements.Count -or $statements[$index + 1].Extent.Text -ne 'Finish 0') {
    throw 'The star offer must be followed by successful installer completion'
}

function Read-Host([string]$Prompt) {
    $script:prompts.Add($Prompt)
    if ($script:readFailure) { throw 'simulated console failure' }
    return $script:answer
}

function Open-GitHubRepository([string]$Url) {
    $script:opened.Add($Url)
    if ($script:openFailure) { throw 'simulated browser failure' }
}

$url = 'https://github.com/KROU4/PS5CameraDriver'
# Use character codes for the Russian "yes" key and the localized star prompt.
$russianYes = [string][char]0x0434
$russianStar = '\u0437\u0432[\u0435\u0451]\u0437\u0434'
$cases = @(
    @{ Name = 'English consent opens the repository'; Answer = 'y'; Prompt = '\bstar\b'; Opens = $true }
    @{ Name = 'Russian consent opens the repository'; Answer = $russianYes; Prompt = $russianStar; Russian = $true; Opens = $true }
    @{ Name = 'refusal leaves the browser closed'; Answer = 'n'; Prompt = '\bstar\b' }
    @{ Name = 'Enter leaves the browser closed'; Answer = ''; Prompt = '\bstar\b' }
    @{ Name = 'EOF leaves the browser closed'; Answer = $null; Prompt = '\bstar\b' }
    @{ Name = 'unrecognized input leaves the browser closed'; Answer = 'yesterday'; Prompt = '\bstar\b' }
    @{ Name = 'console failure leaves the browser closed'; ReadFailure = $true; Prompt = '\bstar\b' }
    @{ Name = 'browser failure preserves successful completion'; Answer = 'y'; Prompt = '\bstar\b'; Opens = $true; OpenFailure = $true }
    @{ Name = '-Yes skips the offer'; Yes = $true }
    @{ Name = '-NoPause skips the offer'; NoPause = $true }
    @{ Name = '-FromMsi skips the offer'; FromMsi = $true }
    @{ Name = 'redirection skips the offer'; Redirected = $true }
)

foreach ($case in $cases) {
    $script:answer = $case['Answer']
    $script:russian = [bool]$case['Russian']
    $script:readFailure = [bool]$case['ReadFailure']
    $script:openFailure = [bool]$case['OpenFailure']
    $script:prompts = [Collections.Generic.List[string]]::new()
    $script:opened = [Collections.Generic.List[string]]::new()
    $Yes = [bool]$case['Yes']
    $NoPause = [bool]$case['NoPause']
    $FromMsi = [bool]$case['FromMsi']
    $interactiveConsole = -not $case['Redirected']

    Offer-GitHubStar

    if ($case['Prompt']) {
        if ($prompts.Count -ne 1 -or $prompts[0] -notmatch $case['Prompt'] -or $prompts[0] -notmatch 'GitHub') {
            throw "$($case.Name): unexpected prompt `"$prompts`""
        }
    } elseif ($prompts.Count -ne 0) {
        throw "$($case.Name): unexpected prompt `"$prompts`""
    }

    if ($case['Opens']) {
        if ($opened.Count -ne 1 -or $opened[0] -cne $url) { throw "$($case.Name): unexpected browser calls $opened" }
    } elseif ($opened.Count -ne 0) {
        throw "$($case.Name): unexpectedly opened $opened"
    }
    Write-Host "PASS $($case.Name)"
}
