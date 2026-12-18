param(
    [Parameter(Mandatory = $true)][string]$Path,
    [int]$MaxAgeMin = 0
)
# Checks that the engine exe contains the console command added by the patch.
$needles = @('r__detail_cold_k')
$ErrorActionPreference = 'Stop'

if (Test-Path -LiteralPath $Path -PathType Container) {
    $files = @(Get-ChildItem -LiteralPath $Path -Filter 'Anomaly*.exe')
} else {
    $files = @(Get-Item -LiteralPath $Path)
}
if ($files.Count -eq 0) { Write-Host '[!] No Anomaly*.exe found'; exit 3 }

$code = 0
$latin1 = [System.Text.Encoding]::GetEncoding(28591)
foreach ($f in $files) {
    $text = $latin1.GetString([System.IO.File]::ReadAllBytes($f.FullName))
    $ok = $true
    foreach ($n in $needles) { if (-not $text.Contains($n)) { $ok = $false } }
    $age = [int]((Get-Date) - $f.LastWriteTime).TotalMinutes
    $line = '{0,-24} {1,6:N1} MB  {2:yyyy-MM-dd HH:mm}  patch: {3}' -f $f.Name, ($f.Length / 1MB), $f.LastWriteTime, $(if ($ok) { 'YES' } else { 'NO (old build)' })
    if ($ok) { Write-Host $line -ForegroundColor Green } else { Write-Host $line -ForegroundColor Red; $code = 1 }
    if ($ok -and $MaxAgeMin -gt 0 -and $age -gt $MaxAgeMin) {
        Write-Host ("[!] File is {0} min old - it was not rebuilt just now" -f $age) -ForegroundColor Yellow
        $code = 2
    }
}
exit $code
