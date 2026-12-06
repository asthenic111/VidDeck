# Prints docs/manual/manual.html (English + Japanese) to docs/manual/VidDeck-Manual.pdf
# with Microsoft Edge in headless mode. Run it after changing the manual and
# commit the PDF; the package script copies it to <app>\manual\.
param(
    [string]$Edge = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$html = Join-Path $root 'docs\manual\manual.html'
$pdf = Join-Path $root 'docs\manual\VidDeck-Manual.pdf'
if (-not (Test-Path -LiteralPath $Edge)) { throw "Microsoft Edge not found: $Edge" }
if (-not (Test-Path -LiteralPath $html)) { throw "Manual source not found: $html" }
$profile = Join-Path ([IO.Path]::GetTempPath()) ('viddeck-manual-' + [Guid]::NewGuid().ToString('N'))
try {
    if (Test-Path -LiteralPath $pdf) { Remove-Item -LiteralPath $pdf }
    $url = ([Uri]$html).AbsoluteUri
    & $Edge --headless=new --disable-gpu --no-first-run --no-pdf-header-footer `
        "--user-data-dir=$profile" "--print-to-pdf=$pdf" $url | Out-Null
    for ($i = 0; $i -lt 60 -and -not (Test-Path -LiteralPath $pdf); $i++) { Start-Sleep -Milliseconds 500 }
    if (-not (Test-Path -LiteralPath $pdf)) { throw 'Edge did not write the PDF.' }
    Write-Output "Manual: $pdf ($((Get-Item -LiteralPath $pdf).Length) bytes)"
} finally {
    if (Test-Path -LiteralPath $profile) { Remove-Item -LiteralPath $profile -Recurse -Force -ErrorAction SilentlyContinue }
}
