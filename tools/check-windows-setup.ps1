# Installs a setup program, checks that the programs start, and uninstalls it.
# With -Signed it also checks every signature. For a CI machine: it installs for
# the current user, over any copy that is already there.
#
#   tools/check-windows-setup.ps1 better-ardop-0.1.0-setup.exe -Signed
param([Parameter(Mandatory)] [string] $Setup, [switch] $Signed)
$ErrorActionPreference = "Stop"
$app = Join-Path $env:LOCALAPPDATA "Programs\Better ARDOP"
$data = Join-Path ([IO.Path]::GetTempPath()) "better-ardop-check"

function Check-Signature($file) {
    $signature = Get-AuthenticodeSignature $file
    if ($signature.Status -ne "Valid") { throw "${file}: $($signature.Status), $($signature.StatusMessage)" }
    if (-not $signature.TimeStamperCertificate) { throw "${file}: the signature has no timestamp" }
    Write-Output "Signed: $(Split-Path -Leaf $file) by $($signature.SignerCertificate.Subject)"
}

if ($Signed) { Check-Signature $Setup }

$run = Start-Process $Setup "/S" -PassThru -Wait
if ($run.ExitCode -ne 0) { throw "The setup program failed with exit code $($run.ExitCode)" }
if ($Signed) {
    Get-ChildItem $app -Recurse -Include *.exe, *.dll | ForEach-Object { Check-Signature $_.FullName }
}

& "$app\pat.exe" version
if ($LASTEXITCODE -ne 0) { throw "pat.exe does not run" }
& "$app\ardopb.exe" --version
if ($LASTEXITCODE -ne 0) { throw "ardopb.exe does not run" }

# A missing library ends the app at once. Otherwise its window comes up and stays.
$running = Start-Process "$app\better-ardop.exe" "--data-dir `"$data`"" -PassThru
try {
    foreach ($attempt in 1..30) {
        Start-Sleep 1
        $running.Refresh()
        if ($running.HasExited) { throw "better-ardop.exe ended with exit code $($running.ExitCode)" }
        if ($running.MainWindowHandle -ne 0) { break }
    }
    if ($running.MainWindowHandle -eq 0) { throw "better-ardop.exe showed no window" }
    Write-Output "Window: $($running.MainWindowTitle)"
} finally {
    if (-not $running.HasExited) { taskkill /PID $running.Id /T /F | Out-Null }
    $running.WaitForExit()
}
Start-Sleep 2   # For Windows to let go of the files.

# The uninstaller starts a copy of itself and returns, so wait for the result.
Start-Process "$app\uninstall.exe" "/S" -Wait
foreach ($attempt in 1..30) {
    if (-not (Test-Path $app)) { break }
    Start-Sleep 1
}
if (Test-Path $app) { throw "The uninstaller left files in $app" }
Write-Output "Installs, runs and uninstalls."
