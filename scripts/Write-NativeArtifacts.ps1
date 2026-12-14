#requires -Version 5.1
function Format-NativeArtifactLine {
    param([string]$Label, [string]$Path)
    if (-not (Test-Path $Path)) {
        return "  $Label : (missing) $Path"
    }
    $f = Get-Item $Path
  return "  $Label : $($f.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss'))  $($f.Length) bytes  $Path"
}

function Write-NativeArtifactSummary {
    param(
        [string[]]$Paths,
        [string]$Heading = "Native outputs (for install bundle verification)"
    )
    if (-not $Paths -or $Paths.Count -eq 0) { return }
    Write-Host ""
    Write-Host $Heading -ForegroundColor DarkCyan
    foreach ($p in $Paths) {
        if ([string]::IsNullOrWhiteSpace($p)) { continue }
        Write-Host (Format-NativeArtifactLine -Label (Split-Path $p -Leaf) -Path $p)
    }
}

function Copy-NativeArtifact {
    param(
        [Parameter(Mandatory)][string]$Source,
        [Parameter(Mandatory)][string]$DestinationFolder,
        [string]$FallbackSource = "",
        [string]$ArtifactName = ""
    )
    $name = if ($ArtifactName) { $ArtifactName } else { Split-Path $Source -Leaf }
    if (Test-Path $Source) {
        Copy-Item $Source (Join-Path $DestinationFolder $name) -Force
        Write-Host "Copied native: $Source"
        return $true
    }
    if ($FallbackSource -and (Test-Path $FallbackSource)) {
        Write-Warning "Primary native missing; using FALLBACK (may be stale): $FallbackSource"
        Copy-Item $FallbackSource (Join-Path $DestinationFolder $name) -Force
        return $true
    }
    return $false
}