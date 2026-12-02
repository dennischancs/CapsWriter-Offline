<#
.SYNOPSIS
Removes the entire build directory in this checkout.
.EXAMPLE
.\clean-win-gui.ps1 -WhatIf
.EXAMPLE
.\clean-win-gui.ps1
#>
[CmdletBinding(SupportsShouldProcess)]
param()

$ErrorActionPreference = 'Stop'
$buildPath = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot 'build'))
try {
    $build = Get-Item -LiteralPath $buildPath -Force
} catch [System.Management.Automation.ItemNotFoundException] {
    return
}

$reparsePoint = [IO.FileAttributes]::ReparsePoint
$readOnly = [IO.FileAttributes]::ReadOnly
if (-not $build.PSIsContainer -or ($build.Attributes -band $reparsePoint) -or
    -not [string]::Equals($build.FullName, $buildPath, [StringComparison]::OrdinalIgnoreCase)) {
    throw "Expected a regular build directory at $buildPath"
}

if (-not $PSCmdlet.ShouldProcess($buildPath, 'Remove the entire build directory')) {
    return
}

# Unlink junctions and symlinks without entering their targets, and clear
# read-only flags on ordinary files before deleting the remaining tree.
$pending = [Collections.Generic.Stack[IO.DirectoryInfo]]::new()
$pending.Push($build)
while ($pending.Count) {
    foreach ($entry in $pending.Pop().EnumerateFileSystemInfos()) {
        if ($entry.Attributes -band $reparsePoint) {
            if ($entry -is [IO.DirectoryInfo]) {
                $entry.Delete($false)
            } else {
                $entry.Delete()
            }
        } elseif ($entry -is [IO.DirectoryInfo]) {
            $pending.Push($entry)
        } elseif ($entry.Attributes -band $readOnly) {
            $entry.Attributes = $entry.Attributes -band (-bnot $readOnly)
        }
    }
}

$build.Delete($true)
