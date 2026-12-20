# @file Build and test Cupid16 with Windows-hosted IA-16 tools.
[CmdletBinding()]
param(
    [ValidateSet('all', 'check', 'test', 'run')]
    [string]$Target = 'all',
    [ValidateRange(1, 64)]
    [int]$Jobs = 4,
    [string]$MsysDirectory = 'C:\msys64',
    [string]$Toolchain = (Join-Path $env:LOCALAPPDATA 'Cupid16-toolchain\prefix'),
    [string]$Python = (Get-Command python.exe -CommandType Application | Select-Object -First 1).Source
)

$ErrorActionPreference = 'Stop'
$msysBin = Join-Path $MsysDirectory 'usr\bin'
$mingwBin = Join-Path $MsysDirectory 'mingw64\bin'
$toolchainBin = Join-Path $Toolchain 'bin'
$make = Join-Path $msysBin 'make.exe'

foreach ($file in @($make, (Join-Path $toolchainBin 'ia16-elf-gcc.exe'),
                     (Join-Path $toolchainBin 'ia16-elf-ld.exe'),
                     (Join-Path $toolchainBin 'ia16-elf-objcopy.exe'))) {
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
        throw "Missing build tool $file"
    }
}

$pythonApp = (Get-Command $Python -CommandType Application | Select-Object -First 1).Source
$platform = & $pythonApp -c 'import sys; print(sys.platform)'
if ($LASTEXITCODE -ne 0 -or $platform -ne 'win32') {
    throw 'Use -Python with a Windows Python executable.'
}

$savedPath = $env:Path
Push-Location (Join-Path $PSScriptRoot '..\..')
try {
    $pythonBin = Split-Path -Parent $pythonApp
    $pythonExe = Split-Path -Leaf $pythonApp
    $env:Path = "$pythonBin;$toolchainBin;$mingwBin;$msysBin;$savedPath"
    & $make "-j$Jobs" "PYTHON=$pythonExe" ($Target.ToLowerInvariant())
    $result = $LASTEXITCODE
} finally {
    Pop-Location
    $env:Path = $savedPath
}
exit $result
