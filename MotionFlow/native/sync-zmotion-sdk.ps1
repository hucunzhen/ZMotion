param(
    [string]$SdkZip = "D:\work\ZMotion开发资料\SDK\Windows_C++_64位.zip",
    [string]$DestDir = (Join-Path $PSScriptRoot "third_party\zmotion")
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $SdkZip)) {
    Write-Error "SDK zip not found: $SdkZip"
}

New-Item -ItemType Directory -Force -Path $DestDir | Out-Null

Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::OpenRead($SdkZip)
try {
    foreach ($name in @("Windows C++（64位）/64DLL/zauxdll.dll", "Windows C++（64位）/64DLL/zmotion.dll")) {
        $entry = $zip.GetEntry($name)
        if (-not $entry) {
            Write-Error "Zip entry missing: $name"
        }
        $outFile = Join-Path $DestDir (Split-Path $name -Leaf)
        $stream = $entry.Open()
        try {
            $fs = [System.IO.File]::Create($outFile)
            try { $stream.CopyTo($fs) } finally { $fs.Dispose() }
        } finally { $stream.Dispose() }
        Write-Host "Wrote $outFile ($($entry.Length) bytes)"
    }
} finally {
    $zip.Dispose()
}

Write-Host "Done. Rebuild Studio or run build-native.ps1 to copy DLLs beside MotionOperatorNative.dll."