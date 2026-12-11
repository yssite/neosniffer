#Requires -Version 7.4
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidatePattern('^[0-9]+\.[0-9]+\.[0-9]+$')]
    [string]$Version
)

& (Join-Path $PSScriptRoot 'Update-Distribution.ps1') -Version $Version -SkipWebsite
