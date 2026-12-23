# ******************************************************************************
# @file    build_exe.ps1
# @brief   Dong goi Edge thanh 1 file LockScope.exe bang PyInstaller.
#          Cach dung: .\build_exe.ps1   (can cai truoc: python -m pip install pyinstaller)
#          File .exe doc config.ini nam cung thu muc voi no.
# ******************************************************************************

# Gap loi thi dung ngay
$ErrorActionPreference = "Stop"

# Kiem tra da cai PyInstaller chua
python -m PyInstaller --version 2>$null | Out-Null
if ($LASTEXITCODE -ne 0) {
    Write-Error "Chua cai PyInstaller. Hay chay: python -m pip install pyinstaller"
    exit 1
}

# File .spec va file trung gian nam trong thu muc build, xoa sau khi xong
$buildDir = Join-Path $PSScriptRoot "build"
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
$specPath = Join-Path $buildDir "LockScope.spec"
$env:LOCKSCOPE_EDGE_DIR = $PSScriptRoot

# Tao file .spec: danh sach file can dong goi va cach tao .exe
@'
import os
import sys
from pathlib import Path
from PyInstaller.utils.hooks import collect_data_files

edge_dir = Path(os.environ["LOCKSCOPE_EDGE_DIR"])

a = Analysis(
    [str(edge_dir / "edge.py")],
    pathex=[str(edge_dir)],
    binaries=[],
    datas=collect_data_files("customtkinter"),
    hiddenimports=[],
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=[],
    noarchive=False,
    optimize=0,
)

# PyInstaller bundles python3t.dll from sys.base_prefix (which forwards to python315t.dll)
# instead of abi3t-compat\python3t.dll (which forwards to python315.dll for GIL builds).
compat_dll = Path(sys.base_prefix) / "abi3t-compat" / "python3t.dll"
ft_dll = f"python3{sys.version_info.minor}t.dll"
if getattr(sys, "_is_gil_enabled", lambda: True)() and compat_dll.is_file():
    a.binaries = [
        (d, str(compat_dll) if d.lower() == "python3t.dll" else s, t)
        for d, s, t in a.binaries
        if d.lower() != ft_dll
    ]

pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.datas,
    [],
    name="LockScope",
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=False,
    console=False,
)
'@ | Set-Content -Path $specPath -Encoding UTF8

# Build, du thanh cong hay loi cung xoa thu muc build
try {
    python -m PyInstaller --clean --noconfirm --distpath $PSScriptRoot --workpath $buildDir $specPath
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
}
finally {
    if (Test-Path $buildDir) {
        Remove-Item -LiteralPath $buildDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

Write-Output ("Da build xong: " + (Join-Path $PSScriptRoot "LockScope.exe"))
