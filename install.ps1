<#
.SYNOPSIS
  Installs, upgrades or removes gpulse on Windows (per user, no admin).

.DESCRIPTION
  Downloads gpulse-windows-x64.zip and SHA256SUMS.txt from the GitHub release
  (or takes them from -Source), verifies the SHA-256 checksum, replaces the
  contents of -InstallDir, adds -InstallDir to the user PATH and runs
  `gpulse.exe --install-shortcut` (Windows Terminal profile + Start-menu entry).
  When no config file exists yet and the console is interactive, it then runs
  the `gpulse config` setup wizard.

  Nothing is changed when the download or the checksum fails, or while gpulse
  is running from -InstallDir. Runs on Windows PowerShell 5.1 and PowerShell 7,
  also when piped to Invoke-Expression.

  Environment (useful with `irm ... | iex`, where parameters cannot be passed;
  explicit parameters win):
    GPULSE_REPO         GitHub repository (default bigalex95/gpulse)
    GPULSE_VERSION      default for -Version
    GPULSE_INSTALL_DIR  default for -InstallDir

  The install directory is dedicated to gpulse: the installer writes a
  .gpulse-install marker into it and refuses to replace or remove a directory
  that is neither absent, empty, marked, nor a plain gpulse unpack (gpulse.exe,
  optionally LICENSE and README.md, nothing else). Drive roots are always refused.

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

.PARAMETER NoConfig
  Do not offer the `gpulse config` setup wizard (it runs only when no config
  file exists and the console is interactive).

.EXAMPLE
  irm https://raw.githubusercontent.com/bigalex95/gpulse/main/install.ps1 | iex

.EXAMPLE
  & ([scriptblock]::Create((irm https://raw.githubusercontent.com/bigalex95/gpulse/main/install.ps1))) -Version 0.1.0

.EXAMPLE
  ./install.ps1 -Source dist -InstallDir $env:TEMP\gpulse-test -NoShortcut -NoPath
#>
param(
    [string]$Version = $(if ($env:GPULSE_VERSION) { $env:GPULSE_VERSION } else { 'latest' }),
    [string]$Source,
    [string]$InstallDir = $(if ($env:GPULSE_INSTALL_DIR) { $env:GPULSE_INSTALL_DIR } else { "$env:LOCALAPPDATA\Programs\gpulse" }),
    [switch]$Uninstall,
    [switch]$NoShortcut,
    [switch]$NoPath,
    [switch]$NoConfig
)

function Invoke-GpulseInstaller {
    param(
        [string]$Version,
        [string]$Source,
        [string]$InstallDir,
        [bool]$Uninstall,
        [bool]$NoShortcut,
        [bool]$NoPath,
        [bool]$NoConfig
    )

    # Function scope: these do not leak into the caller's session under iex.
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'

    $AppName = 'gpulse'
    $Repo = if ($env:GPULSE_REPO) { $env:GPULSE_REPO } else { 'bigalex95/gpulse' }
    $Asset = "$AppName-windows-x64.zip"
    $SumsName = 'SHA256SUMS.txt'

    $Marker = ".$AppName-install"

    # Returns the full install path; refuses empty paths and drive/share roots.
    # Stray quotes are dropped: `-File x.ps1 -InstallDir "C:\a b\"` arrives as C:\a b".
    function Resolve-GpulseInstallDir([string]$Path) {
        if (-not $Path -or -not $Path.Trim().Trim('"')) { throw 'the install directory is empty' }
        $full = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path.Trim().Trim('"'))
        $full = [IO.Path]::GetFullPath($full)
        $root = [IO.Path]::GetPathRoot($full)
        if (-not $root -or $full.TrimEnd('\', '/') -ieq $root.TrimEnd('\', '/')) {
            throw "refusing to use a drive or share root as the install directory: $full"
        }
        return $full.TrimEnd('\', '/')
    }

    # Throws unless $Dir is absent, empty, carries the marker, or is a plain unpack
    # of a gpulse archive (installs made before the marker existed): gpulse.exe,
    # optionally with LICENSE and README.md, nothing else. LICENSE/README.md alone
    # are not enough: they could be anyone's. $Uninstall picks the refusal wording.
    function Assert-GpulseInstallDirOwned([string]$Dir, [string]$AppName, [string]$Marker, [bool]$Uninstall) {
        if (-not (Test-Path -LiteralPath $Dir)) { return }
        if (-not (Test-Path -LiteralPath $Dir -PathType Container)) {
            throw "$Dir exists and is not a directory"
        }
        $names = @(Get-ChildItem -LiteralPath $Dir -Force | ForEach-Object { $_.Name })
        if ($names.Count -eq 0 -or $names -contains $Marker) { return }
        $known = @("$AppName.exe", 'LICENSE', 'README.md')
        $other = @($names | Where-Object { $known -notcontains $_ })
        if ($other.Count -eq 0 -and $names -contains "$AppName.exe") { return }
        $list = if ($other.Count -gt 0) { ($other | Select-Object -First 5) -join ', ' } else { ($names -join ', ') + ", no $AppName.exe" }
        if ($Uninstall) {
            throw "$Dir is not a $AppName install directory (it contains: $list). Refusing to remove it; nothing was changed."
        }
        throw "$Dir is not a $AppName install directory (it contains: $list). Choose an empty or dedicated directory; nothing was changed."
    }

    # Defaults again here in case a host evaluates the script without its param block.
    if (-not $Version) { $Version = if ($env:GPULSE_VERSION) { $env:GPULSE_VERSION } else { 'latest' } }
    if (-not $InstallDir) {
        $InstallDir = if ($env:GPULSE_INSTALL_DIR) { $env:GPULSE_INSTALL_DIR } else { "$env:LOCALAPPDATA\Programs\$AppName" }
    }
    $InstallDir = Resolve-GpulseInstallDir $InstallDir
    $exe = Join-Path $InstallDir "$AppName.exe"

    function Assert-NotRunning {
        $target = [IO.Path]::GetFullPath($exe)
        $running = @(Get-Process -Name $AppName -ErrorAction SilentlyContinue | Where-Object {
                $p = $null
                try { $p = $_.Path } catch { }
                $p -and ([IO.Path]::GetFullPath($p) -ieq $target)
            })
        if ($running.Count -gt 0) {
            throw "$AppName is running from $InstallDir (PID $($running[0].Id)). Close it and run the installer again."
        }
    }

    function Remove-Leftover([string]$Dir) {
        if (-not (Test-Path -LiteralPath $Dir)) { return }
        try {
            Remove-Item -LiteralPath $Dir -Recurse -Force
        } catch {
            Write-Warning "could not remove ${Dir}: $($_.Exception.Message) Delete it manually."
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

    $parent = Split-Path -Parent $InstallDir
    $backup = Join-Path $parent (".$AppName-old-" + [Guid]::NewGuid().ToString('N'))

    if ($Uninstall) {
        Assert-GpulseInstallDirOwned $InstallDir $AppName $Marker $true
        Assert-NotRunning
        if (Test-Path -LiteralPath $InstallDir) {
            # Move aside first: fails as a whole (nothing removed) if anything is in use.
            try {
                [IO.Directory]::Move($InstallDir, $backup)
            } catch {
                throw "cannot remove ${InstallDir}: $($_.Exception.Message) Close programs using it and try again. Nothing was changed."
            }
            $oldExe = Join-Path $backup "$AppName.exe"
            if ((Test-Path -LiteralPath $oldExe -PathType Leaf) -and -not $NoShortcut) {
                # A failure here must not stop the uninstall half-way (backup left
                # behind, PATH entry kept): warn and carry on.
                try {
                    & $oldExe --uninstall-shortcut
                    if ($LASTEXITCODE -ne 0) { Write-Warning "$AppName --uninstall-shortcut exited with $LASTEXITCODE" }
                } catch {
                    Write-Warning "could not run $AppName --uninstall-shortcut: $($_.Exception.Message) Remove the Windows Terminal profile and Start-menu entry manually."
                }
            }
            Remove-Leftover $backup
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

    Assert-GpulseInstallDirOwned $InstallDir $AppName $Marker
    Assert-NotRunning

    $tmp = Join-Path ([IO.Path]::GetTempPath()) ("$AppName-install-" + [Guid]::NewGuid().ToString('N'))
    [void][IO.Directory]::CreateDirectory($tmp)
    $stage = Join-Path $parent (".$AppName-new-" + [Guid]::NewGuid().ToString('N'))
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
        Set-Content -LiteralPath (Join-Path $stage $Marker) -Encoding ascii `
            -Value "$AppName install directory, managed by install.ps1. Removed by install.ps1 -Uninstall."

        # Swap directories: the old install is moved aside and restored on failure,
        # so the install dir is never left half-written.
        Assert-GpulseInstallDirOwned $InstallDir $AppName $Marker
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
            $moveError = $_.Exception.Message
            if ($hadOld) {
                try {
                    [IO.Directory]::Move($backup, $InstallDir)
                } catch {
                    throw "cannot create ${InstallDir}: $moveError Restoring the previous install also failed ($($_.Exception.Message)); it is kept at $backup."
                }
            }
            throw "cannot create ${InstallDir}: $moveError Nothing was changed."
        }
        if ($hadOld) { Remove-Leftover $backup }
        Write-Host "installed $exe"
    } finally {
        Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
        Remove-Leftover $stage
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

    if (-not $NoConfig) {
        # Older releases reject --print-config-path (exit 2, usage on stderr): skip
        # quietly. 'Continue' keeps stderr from becoming a terminating error on 5.1.
        $cfg = $null
        $eap = $ErrorActionPreference
        $enc = $null
        try {
            $ErrorActionPreference = 'Continue'
            # gpulse prints the path as UTF-8; decode it as such (restored below).
            try { $enc = [Console]::OutputEncoding; [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch { $enc = $null }
            $out = & $exe --print-config-path 2>$null
            if ($LASTEXITCODE -eq 0) { $cfg = ([string](@($out) | Select-Object -First 1)).Trim() }
        } catch {
            $cfg = $null
        } finally {
            if ($enc) { try { [Console]::OutputEncoding = $enc } catch { } }
            $ErrorActionPreference = $eap
        }
        if ($cfg) {
            if (Test-Path -LiteralPath $cfg) {
                Write-Host "run '$AppName config' to change settings"
            } elseif ([Environment]::UserInteractive -and -not [Console]::IsInputRedirected -and -not [Console]::IsOutputRedirected) {
                & $exe config
                if ($LASTEXITCODE -ne 0) { Write-Host "setup skipped; run '$AppName config' later" }
            } else {
                Write-Host "run '$AppName config' to set up gpulse"
            }
        }
    }

    & $exe --version
}

Invoke-GpulseInstaller -Version $Version -Source $Source -InstallDir $InstallDir `
    -Uninstall:$Uninstall.IsPresent -NoShortcut:$NoShortcut.IsPresent -NoPath:$NoPath.IsPresent `
    -NoConfig:$NoConfig.IsPresent
