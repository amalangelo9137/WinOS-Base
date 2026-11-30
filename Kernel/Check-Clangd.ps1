param(
    [string]$ClangdPath
)

$ErrorActionPreference = "Stop"
$KernelDirectory = Split-Path -Parent $MyInvocation.MyCommand.Path

if ([string]::IsNullOrWhiteSpace($ClangdPath)) {
    $clangdCommand = Get-Command clangd.exe -ErrorAction SilentlyContinue
    if ($clangdCommand) {
        $ClangdPath = $clangdCommand.Source
    }
}

if ([string]::IsNullOrWhiteSpace($ClangdPath) -or -not (Test-Path -LiteralPath $ClangdPath)) {
    $ClangdPath = Read-Host "Paste the full path to clangd.exe"
}

if (-not (Test-Path -LiteralPath $ClangdPath)) {
    Write-Error "clangd.exe was not found at: $ClangdPath"
    exit 1
}

$ClangdPath = (Resolve-Path -LiteralPath $ClangdPath).Path
$SourceFiles = Get-ChildItem -LiteralPath $KernelDirectory -Recurse -File -Filter "*.cpp"

if (-not $SourceFiles) {
    Write-Host "No C++ source files were found under $KernelDirectory"
    exit 1
}

Push-Location $KernelDirectory
try {
    $Failures = 0

    foreach ($SourceFile in $SourceFiles) {
        Write-Host ""
        Write-Host "Checking $($SourceFile.FullName)" -ForegroundColor Cyan

        & $ClangdPath "--check=$($SourceFile.FullName)" "--log=error"
        if ($LASTEXITCODE -ne 0) {
            $Failures++
        }
    }

    Write-Host ""
    if ($Failures -eq 0) {
        Write-Host "clangd checks finished. Review the diagnostics above; this checks parsing, not linking or the MSVC build." -ForegroundColor Green
    }
    else {
        Write-Host "$Failures file check(s) returned a non-zero exit code. Review the diagnostics above." -ForegroundColor Yellow
    }
}
finally {
    Pop-Location
}
