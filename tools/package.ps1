<#
.SYNOPSIS
  Packages the Windows build into <Out>/<AppName>-windows-x64.zip.

.DESCRIPTION
  The archive holds the executable, LICENSE and README.md at its root.
  Missing LICENSE/README.md produce a warning; a missing executable is fatal.
  Runs on Windows PowerShell 5.1 and PowerShell 7.

.EXAMPLE
  tools/package.ps1 -Exe build/win/Release/gpulse.exe -Out dist
#>
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Out,
    [string]$AppName = 'gpulse'
)

$ErrorActionPreference = 'Stop'

if (-not (Test-Path -LiteralPath $Exe -PathType Leaf)) {
    Write-Error "executable not found: $Exe" -ErrorAction Continue
    exit 1
}

$root = Split-Path -Parent $PSScriptRoot
if (-not (Test-Path -LiteralPath $Out)) {
    New-Item -ItemType Directory -Path $Out -Force | Out-Null
}
$outDir = (Resolve-Path -LiteralPath $Out).Path
$zip = Join-Path $outDir "$AppName-windows-x64.zip"

$stage = Join-Path ([System.IO.Path]::GetTempPath()) ("$AppName-pkg-" + [System.Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    # Copy first: the executable may be in use, which Compress-Archive cannot read.
    Copy-Item -LiteralPath $Exe -Destination (Join-Path $stage "$AppName.exe")
    foreach ($name in @('LICENSE', 'README.md')) {
        $src = Join-Path $root $name
        if (Test-Path -LiteralPath $src -PathType Leaf) {
            Copy-Item -LiteralPath $src -Destination (Join-Path $stage $name)
        } else {
            Write-Warning "$name not found; packaging without it"
        }
    }

    if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
    $items = Get-ChildItem -LiteralPath $stage | ForEach-Object { $_.FullName }
    Compress-Archive -LiteralPath $items -DestinationPath $zip -CompressionLevel Optimal
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host "wrote $zip"
