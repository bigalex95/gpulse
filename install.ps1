<#
.SYNOPSIS
  Installs, upgrades or removes gpulse on Windows (per user, no admin).

.DESCRIPTION
  Downloads gpulse-windows-x64.zip and SHA256SUMS.txt from the GitHub release
  (or takes them from -Source), verifies the SHA-256 checksum, replaces the
  contents of -InstallDir, adds -InstallDir to the user PATH and runs
  `gpulse.exe --install-shortcut` (Windows Terminal profile + Start-menu entry).

  Nothing is changed when the download or the checksum fails, or while gpulse
  is running from -InstallDir. Runs on Windows PowerShell 5.1 and PowerShell 7,
  also when piped to Invoke-Expression.

  The GitHub repository is taken from $env:GPULSE_REPO (default OWNER/gpulse).

.PARAMETER Version
  Release to install: 'latest' (default) or a version such as 0.1.0 / v0.1.0.

.PARAMETER Source
  Local directory holding gpulse-windows-x64.zip and SHA256SUMS.txt
  (sha256sum format: "<hash>  <file>") instead of downloading them.

.PARAMETER InstallDir
  Install directory. Default: %LOCALAPPDATA%\Programs\gpulse.

.PARAMETER Uninstall
  Remove the shortcut, the install directory and its user PATH entry.

.PARAMETER NoShortcut
  Testing aid: do not run --install-shortcut / --uninstall-shortcut.

.PARAMETER NoPath
  Testing aid: do not add or remove the user PATH entry.

.EXAMPLE
  irm https://raw.githubusercontent.com/OWNER/gpulse/main/install.ps1 | iex

.EXAMPLE
  & ([scriptblock]::Create((irm https://raw.githubusercontent.com/OWNER/gpulse/main/install.ps1))) -Version 0.1.0

.EXAMPLE
  ./install.ps1 -Source dist -InstallDir $env:TEMP\gpulse-test -NoShortcut -NoPath
#>
param(
    [string]$Version = 'latest',
    [string]$Source,
    [string]$InstallDir = "$env:LOCALAPPDATA\Programs\gpulse",
    [switch]$Uninstall,
    [switch]$NoShortcut,
    [switch]$NoPath
)

function Invoke-GpulseInstaller {
    param(
        [string]$Version,
        [string]$Source,
        [string]$InstallDir,
        [bool]$Uninstall,
        [bool]$NoShortcut,
        [bool]$NoPath
    )

    # Function scope: these do not leak into the caller's session under iex.
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'

    $AppName = 'gpulse'
    $Repo = if ($env:GPULSE_REPO) { $env:GPULSE_REPO } else { 'OWNER/gpulse' }
    $Asset = "$AppName-windows-x64.zip"
    $SumsName = 'SHA256SUMS.txt'

    # Defaults again here in case a host evaluates the script without its param block.
    if (-not $Version) { $Version = 'latest' }
    if (-not $InstallDir) { $InstallDir = "$env:LOCALAPPDATA\Programs\$AppName" }
    $InstallDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($InstallDir).TrimEnd('\')
    $exe = Join-Path $InstallDir "$AppName.exe"

    function Assert-NotRunning {
        $running = @(Get-Process -Name $AppName -ErrorAction SilentlyContinue |
            Where-Object { $_.Path -and ($_.Path -ieq $exe) })
        if ($running.Count -gt 0) {
            throw "$AppName is running from $InstallDir (PID $($running[0].Id)). Close it and run the installer again."
        }
    }

    function Get-UserPathEntries {
        $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey('Environment')
        try {
            $raw = $key.GetValue('Path', '', [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
        } finally { $key.Close() }
        return @(([string]$raw).Split(';') | Where-Object { $_ -ne '' })
    }

    function Test-SamePath([string]$a, [string]$b) {
        $x = [Environment]::ExpandEnvironmentVariables($a).TrimEnd('\')
        $y = [Environment]::ExpandEnvironmentVariables($b).TrimEnd('\')
        return $x -ieq $y
    }

    function Set-UserPathEntries([string[]]$entries) {
        $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey('Environment', $true)
        try {
            $key.SetValue('Path', ($entries -join ';'), [Microsoft.Win32.RegistryValueKind]::ExpandString)
        } finally { $key.Close() }
        # Setting a user variable through .NET broadcasts WM_SETTINGCHANGE so new
        # shells see the PATH change; the helper variable is removed again.
        [Environment]::SetEnvironmentVariable('GPULSE_INSTALLER_REFRESH', '1', 'User')
        [Environment]::SetEnvironmentVariable('GPULSE_INSTALLER_REFRESH', $null, 'User')
    }

    if ($Uninstall) {
        Assert-NotRunning
        if ((Test-Path -LiteralPath $exe -PathType Leaf) -and -not $NoShortcut) {
            & $exe --uninstall-shortcut
            if ($LASTEXITCODE -ne 0) { Write-Warning "$AppName --uninstall-shortcut exited with $LASTEXITCODE" }
        }
        if (Test-Path -LiteralPath $InstallDir) {
            Remove-Item -LiteralPath $InstallDir -Recurse -Force
        }
        if (-not $NoPath) {
            $entries = Get-UserPathEntries
            $kept = @($entries | Where-Object { -not (Test-SamePath $_ $InstallDir) })
            if ($kept.Count -ne $entries.Count) {
                Set-UserPathEntries $kept
                Write-Host "removed $InstallDir from the user PATH"
            }
        }
        Write-Host "$AppName uninstalled from $InstallDir"
        return
    }

    if ($Version -ne 'latest' -and $Version -notmatch '^v?\d+\.\d+\.\d+([-+][0-9A-Za-z.-]+)?$') {
        throw "invalid -Version '$Version' (expected 'latest' or e.g. 0.1.0)"
    }

    Assert-NotRunning

    $tmp = Join-Path ([IO.Path]::GetTempPath()) ("$AppName-install-" + [Guid]::NewGuid().ToString('N'))
    [void][IO.Directory]::CreateDirectory($tmp)
    $parent = Split-Path -Parent $InstallDir
    $stage = Join-Path $parent (".$AppName-new-" + [Guid]::NewGuid().ToString('N'))
    $backup = Join-Path $parent (".$AppName-old-" + [Guid]::NewGuid().ToString('N'))
    try {
        $zip = Join-Path $tmp $Asset
        $sums = Join-Path $tmp $SumsName
        if ($Source) {
            $src = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Source)
            foreach ($name in @($Asset, $SumsName)) {
                $p = Join-Path $src $name
                if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { throw "$p not found" }
                Copy-Item -LiteralPath $p -Destination (Join-Path $tmp $name)
            }
        } else {
            # Windows PowerShell 5.1 may not offer TLS 1.2 by default.
            [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
            $base = if ($Version -eq 'latest') {
                "https://github.com/$Repo/releases/latest/download"
            } else {
                "https://github.com/$Repo/releases/download/v$($Version.TrimStart('v'))"
            }
            foreach ($name in @($Asset, $SumsName)) {
                Write-Host "downloading $base/$name"
                Invoke-WebRequest -UseBasicParsing -Uri "$base/$name" -OutFile (Join-Path $tmp $name)
            }
        }

        $expected = $null
        foreach ($line in (Get-Content -LiteralPath $sums)) {
            if ($line -match '^\s*([0-9a-fA-F]{64})\s+\*?(.+?)\s*$' -and $Matches[2] -eq $Asset) {
                $expected = $Matches[1]
                break
            }
        }
        if (-not $expected) { throw "$SumsName has no entry for $Asset" }
        $actual = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash
        if ($actual -ine $expected) {
            throw "checksum mismatch for ${Asset}: expected $expected, got $actual. Nothing was changed."
        }
        Write-Host "checksum OK"

        [void][IO.Directory]::CreateDirectory($parent)
        # ZipFile instead of Expand-Archive: its -DestinationPath expands wildcards.
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [IO.Compression.ZipFile]::ExtractToDirectory($zip, $stage)
        if (-not (Test-Path -LiteralPath (Join-Path $stage "$AppName.exe") -PathType Leaf)) {
            throw "$Asset does not contain $AppName.exe"
        }

        # Swap directories: the old install is moved aside and restored on failure,
        # so the install dir is never left half-written.
        Assert-NotRunning
        $hadOld = Test-Path -LiteralPath $InstallDir
        if ($hadOld) {
            try {
                [IO.Directory]::Move($InstallDir, $backup)
            } catch {
                throw "cannot replace ${InstallDir}: $($_.Exception.Message) Close programs using it and try again. Nothing was changed."
            }
        }
        try {
            [IO.Directory]::Move($stage, $InstallDir)
        } catch {
            if ($hadOld) { [IO.Directory]::Move($backup, $InstallDir) }
            throw "cannot create ${InstallDir}: $($_.Exception.Message) Nothing was changed."
        }
        if ($hadOld) { Remove-Item -LiteralPath $backup -Recurse -Force -ErrorAction SilentlyContinue }
        Write-Host "installed $exe"
    } finally {
        Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
        if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue }
    }

    if (-not $NoPath) {
        $entries = Get-UserPathEntries
        if (-not ($entries | Where-Object { Test-SamePath $_ $InstallDir })) {
            Set-UserPathEntries (@($entries) + $InstallDir)
            Write-Host "added $InstallDir to the user PATH (open a new terminal to use it)"
        }
        if (-not (@($env:Path.Split(';')) | Where-Object { $_ -and (Test-SamePath $_ $InstallDir) })) {
            $env:Path = $env:Path.TrimEnd(';') + ';' + $InstallDir
        }
    }

    if (-not $NoShortcut) {
        & $exe --install-shortcut
        if ($LASTEXITCODE -ne 0) { Write-Warning "$AppName --install-shortcut exited with $LASTEXITCODE" }
    }

    & $exe --version
}

Invoke-GpulseInstaller -Version $Version -Source $Source -InstallDir $InstallDir `
    -Uninstall:$Uninstall.IsPresent -NoShortcut:$NoShortcut.IsPresent -NoPath:$NoPath.IsPresent
