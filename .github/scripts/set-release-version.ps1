param(
    [Parameter(Mandatory = $true)]
    [string]$TagName,
    [string]$ResourcePath = (Join-Path $PSScriptRoot '../../FlashGot/FlashGot.rc'),
    [string]$VersionPath = (Join-Path $PSScriptRoot '../../VERSION')
)

$ErrorActionPreference = 'Stop'

if ($TagName -cnotmatch '^v(?<version>[0-9]+\.[0-9]+\.[0-9]+(?:\.[0-9]+)?)(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?$') {
    throw "Invalid release tag '$TagName'. Expected a v prefix and three or four numeric components, with optional prerelease and build metadata."
}

$parts = @($Matches.version.Split('.') | ForEach-Object {
    $part = 0
    if (-not [int]::TryParse($_, [ref]$part) -or $part -gt 65535) {
        throw 'Windows version components must be between 0 and 65535.'
    }
    $part
})
if ($parts.Count -eq 3) {
    $parts += 0
}
$numericVersion = $parts -join ','
$fileVersion = $parts -join '.'
$productVersion = $TagName -creplace '^v', ''

$resource = [System.IO.File]::ReadAllText($ResourcePath)
$replacements = @(
    @{ Pattern = '(?m)^(\s*FILEVERSION\s+)[^\r\n]+'; Value = '${1}' + $numericVersion },
    @{ Pattern = '(?m)^(\s*PRODUCTVERSION\s+)[^\r\n]+'; Value = '${1}' + $numericVersion },
    @{ Pattern = '(?m)^(\s*VALUE "FileVersion",\s*)"[^"]*"'; Value = '${1}"' + $fileVersion + '"' },
    @{ Pattern = '(?m)^(\s*VALUE "ProductVersion",\s*)"[^"]*"'; Value = '${1}"' + $productVersion + '"' }
)
foreach ($replacement in $replacements) {
    if ([regex]::Matches($resource, $replacement.Pattern).Count -ne 1) {
        throw "Expected exactly one version field matching '$($replacement.Pattern)' in $ResourcePath."
    }
    $resource = [regex]::Replace($resource, $replacement.Pattern, $replacement.Value)
}

[System.IO.File]::WriteAllText($ResourcePath, $resource, [System.Text.UTF8Encoding]::new($false))
[System.IO.File]::WriteAllText($VersionPath, "$TagName`n", [System.Text.UTF8Encoding]::new($false))
Write-Output "Release tag: $TagName; Windows file version: $fileVersion"
