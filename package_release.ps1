param(
    [string]$OutZip = "NVGN_clean.zip"
)

$ErrorActionPreference = "Stop"

$root = $PSScriptRoot
$zipPath = if ([System.IO.Path]::IsPathRooted($OutZip)) { $OutZip } else { Join-Path $root $OutZip }
$stageDir = Join-Path ([System.IO.Path]::GetTempPath()) ("nvgn_pkg_" + [System.Guid]::NewGuid().ToString("N"))

try {
    New-Item -ItemType Directory -Path $stageDir | Out-Null

    $files = Get-ChildItem -Path $root -Recurse -File -Force | Where-Object {
        $rel = $_.FullName.Substring($root.Length).TrimStart('\', '/')
        if ($rel -match '(^|[\\/])(\.git|\.pio|\.vscode|__pycache__|\.venv)([\\/]|$)') { return $false }
        if ($rel -match '^edge[\\/](build|dist)([\\/]|$)') { return $false }
        if ($rel -like '*.pyc' -or $rel -like '*.exe' -or $rel -like '*.spec') { return $false }
        if ($rel -match '^[^\\/]+\.zip$') { return $false }
        # Firmware da build chua san khoa AES va PIN admin
        if ($rel -match '\.(bin|elf|hex|sfw)$' -or $_.Name -like '~$*') { return $false }
        if ($rel -like 'STM32\keys\*.key' -or $rel -like 'STM32/keys/*.key') { return $false }
        if ($rel -ieq 'STM32\include\comm_key.h' -or $rel -ieq 'STM32/include/comm_key.h') { return $false }
        if ($rel -ieq 'STM32-bootloader\include\config.h' -or $rel -ieq 'STM32-bootloader/include/config.h') { return $false }
        if ($rel -ieq 'edge\config.ini' -or $rel -ieq 'edge/config.ini') { return $false }
        if ($rel -match '^edge[\\/]events\.db(-.*)?$') { return $false }
        return $true
    }

    foreach ($f in $files) {
        $rel = $f.FullName.Substring($root.Length).TrimStart('\', '/')
        $dst = Join-Path $stageDir $rel
        $dstDir = Split-Path -Parent $dst
        if (-not (Test-Path $dstDir)) {
            New-Item -ItemType Directory -Path $dstDir -Force | Out-Null
        }
        Copy-Item -LiteralPath $f.FullName -Destination $dst -Force
    }

    $leaked = Get-ChildItem -Path $stageDir -Recurse -File -Force | Where-Object {
        $rel = $_.FullName.Substring($stageDir.Length).TrimStart('\', '/')
        ($_.Extension -in '.key', '.bin', '.elf', '.hex', '.sfw') -or
        ($rel -ieq 'STM32\include\comm_key.h') -or
        ($rel -ieq 'STM32-bootloader\include\config.h') -or
        ($rel -ieq 'edge\config.ini') -or
        ($rel -match '^edge[\\/]events\.db')
    }
    if ($leaked) {
        $names = ($leaked | ForEach-Object { $_.FullName }) -join ", "
        throw "Phat hien file bi mat trong ban dong goi: $names"
    }

    if (Test-Path $zipPath) {
        Remove-Item -LiteralPath $zipPath -Force
    }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [System.IO.Compression.ZipFile]::CreateFromDirectory($stageDir, $zipPath)
    Write-Output "Da dong goi $($files.Count) file vao $zipPath (da loai bo secret & build artifacts)."
}
finally {
    if (Test-Path $stageDir) {
        Remove-Item -LiteralPath $stageDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
