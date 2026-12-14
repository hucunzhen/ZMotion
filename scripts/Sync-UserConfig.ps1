#requires -Version 5.1
<#
  用户配置默认不覆盖。打包前 Backup、打包后 Sync + Restore。
  强制覆盖：-OverwriteUserFiles 或环境变量 PLATFORM_OVERWRITE_USER_CONFIG=1
#>

$script:UserConfigFileNames = @("appsettings.json", "monitor-sample-state.json")

function Backup-UserConfigDir {
    param([string]$Dir)
    $backup = @{}
    if (-not (Test-Path $Dir)) { return $backup }
    foreach ($name in $script:UserConfigFileNames) {
        $p = Join-Path $Dir $name
        if (Test-Path $p) {
            $backup[$name] = [System.IO.File]::ReadAllBytes($p)
        }
    }
    return $backup
}

function Restore-UserConfigDir {
    param(
        [string]$Dir,
        [hashtable]$Backup
    )
    if ($null -eq $Backup -or $Backup.Count -eq 0) { return }
    New-Item -ItemType Directory -Force -Path $Dir | Out-Null
    foreach ($kv in $Backup.GetEnumerator()) {
        $path = Join-Path $Dir $kv.Key
        [System.IO.File]::WriteAllBytes($path, $kv.Value)
        Write-Host "  restored user $($kv.Key)" -ForegroundColor Yellow
    }
}

function Sync-UserConfigFiles {
    param(
        [Parameter(Mandatory)]
        [string]$SourceAppsettings,

        [Parameter(Mandatory)]
        [string]$DestConfigDir,

        [switch]$OverwriteUserFiles,

        # 仅更新 example，不写入 appsettings.json（Studio 与 PF 共用一份配置）
        [switch]$ExampleOnly
    )

    if ($env:PLATFORM_OVERWRITE_USER_CONFIG -eq "1") {
        $OverwriteUserFiles = $true
    }

    New-Item -ItemType Directory -Force -Path $DestConfigDir | Out-Null
    if (-not (Test-Path $SourceAppsettings)) {
        throw "Missing template: $SourceAppsettings"
    }

    $exampleDest = Join-Path $DestConfigDir "appsettings.json.example"
    Copy-Item -Path $SourceAppsettings -Destination $exampleDest -Force
    Write-Host "  updated appsettings.json.example" -ForegroundColor DarkGray

    $destApp = Join-Path $DestConfigDir "appsettings.json"
    if ($ExampleOnly) {
        Write-Host "  example only (runtime uses Platform Foundation / ZMOTION_CONFIG_ROOT)" -ForegroundColor DarkGray
    } elseif ($OverwriteUserFiles -or -not (Test-Path $destApp)) {
        Copy-Item -Path $SourceAppsettings -Destination $destApp -Force
        Write-Host "  appsettings.json ($(
            if ($OverwriteUserFiles) { 'overwritten' } else { 'seeded' }))"
    } else {
        Write-Host "  kept existing appsettings.json" -ForegroundColor Yellow
        Merge-AppsettingsMissingKeys -TemplatePath $SourceAppsettings -DestPath $destApp
    }

    $srcState = Join-Path (Split-Path $SourceAppsettings -Parent) "monitor-sample-state.json"
    $destState = Join-Path $DestConfigDir "monitor-sample-state.json"
    if (Test-Path $destState) {
        if ($OverwriteUserFiles) {
            if (Test-Path $srcState) {
                Copy-Item -Path $srcState -Destination $destState -Force
            }
            Write-Host "  monitor-sample-state.json (overwritten)" -ForegroundColor DarkGray
        } else {
            Write-Host "  kept existing monitor-sample-state.json" -ForegroundColor Yellow
        }
    } elseif (Test-Path $srcState) {
        Copy-Item -Path $srcState -Destination $destState -Force
        Write-Host "  seeded monitor-sample-state.json" -ForegroundColor DarkGray
    }
}

function Merge-AppsettingsMissingKeys {
    param(
        [Parameter(Mandatory)]
        [string]$TemplatePath,
        [Parameter(Mandatory)]
        [string]$DestPath
    )
    if (-not (Test-Path $TemplatePath) -or -not (Test-Path $DestPath)) { return }
    $editorBin = $env:PLATFORM_CONFIG_EDITOR_EXE
    if (-not $editorBin -or -not (Test-Path $editorBin)) {
        $candidates = @(
            (Join-Path $PSScriptRoot "..\PlatformFoundation\dist\installer-publish\PlatformConfig.Editor.exe"),
            (Join-Path $PSScriptRoot "..\PlatformFoundation\src\PlatformConfig.Editor\bin\x64\Release\net9.0-windows\win-x64\PlatformConfig.Editor.exe")
        )
        foreach ($c in $candidates) {
            if (Test-Path $c) { $editorBin = $c; break }
        }
    }
    if ($editorBin -and (Test-Path $editorBin)) {
        & $editorBin --merge-config $TemplatePath $DestPath | Out-Null
        if ($LASTEXITCODE -eq 0) {
            Write-Host "  merged missing keys into appsettings.json" -ForegroundColor DarkGray
        }
        return
    }
    Write-Host "  (skip merge: PlatformConfig.Editor.exe not built)" -ForegroundColor DarkGray
}