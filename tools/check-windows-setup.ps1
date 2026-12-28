# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
# Installs a setup program for one user and for everyone, checks that the programs
# start and that only one copy stays, and uninstalls it. With -Signed it also checks
# every signature. For a CI machine: it needs an administrator, and replaces any copy
# that is already there.
#
#   tools/check-windows-setup.ps1 post73-0.1.0-setup.exe -Signed
param([Parameter(Mandatory)] [string] $Setup, [switch] $Signed)
$ErrorActionPreference = "Stop"
$mine = Join-Path $env:LOCALAPPDATA "Programs\Post73"
$shared = Join-Path $env:ProgramFiles "Post73"
$data = Join-Path ([IO.Path]::GetTempPath()) "post73-check"

function Check-Signature($file) {
    $signature = Get-AuthenticodeSignature $file
    if ($signature.Status -ne "Valid") { throw "${file}: $($signature.Status), $($signature.StatusMessage)" }
    if (-not $signature.TimeStamperCertificate) { throw "${file}: the signature has no timestamp" }
    Write-Output "Signed: $(Split-Path -Leaf $file) by $($signature.SignerCertificate.Subject)"
}

if ($Signed) { Check-Signature $Setup }

function Install($choice, $app, $other) {
    $run = Start-Process $Setup (@("/S") + $choice) -PassThru -Wait
    if ($run.ExitCode -ne 0) { throw "Setup $choice failed with exit code $($run.ExitCode)" }
    if (-not (Test-Path "$app\post73.exe")) { throw "Setup $choice did not install to $app" }
    if (Test-Path $other) { throw "Setup $choice left a copy in $other" }
}

function Uninstall($app) {
    # The uninstaller starts a copy of itself and returns, so wait for the result.
    Start-Process "$app\uninstall.exe" "/S" -Wait
    foreach ($attempt in 1..30) {
        if (-not (Test-Path $app)) { return }
        Start-Sleep 1
    }
    throw "The uninstaller left files in $app"
}

# Without a choice, setup keeps to the one made before.
Install "/CurrentUser" $mine $shared
Install "/AllUsers" $shared $mine
Install @() $shared $mine
Uninstall $shared
Write-Output "Installs for everyone, and uninstalls."
Install "/AllUsers" $shared $mine
Install "/CurrentUser" $mine $shared
Install @() $mine $shared
$app = $mine
if ($Signed) {
    Get-ChildItem $app -Recurse -Include *.exe, *.dll | ForEach-Object { Check-Signature $_.FullName }
}

& "$app\pat.exe" version
if ($LASTEXITCODE -ne 0) { throw "pat.exe does not run" }
& "$app\ardopb.exe" --version
if ($LASTEXITCODE -ne 0) { throw "ardopb.exe does not run" }

# A missing library ends the app at once. Otherwise its window comes up and stays.
$running = Start-Process "$app\post73.exe" "--data-dir `"$data`"" -PassThru
try {
    foreach ($attempt in 1..30) {
        Start-Sleep 1
        $running.Refresh()
        if ($running.HasExited) { throw "post73.exe ended with exit code $($running.ExitCode)" }
        if ($running.MainWindowHandle -ne 0) { break }
    }
    if ($running.MainWindowHandle -eq 0) { throw "post73.exe showed no window" }
    Write-Output "Window: $($running.MainWindowTitle)"
} finally {
    if (-not $running.HasExited) { taskkill /PID $running.Id /T /F | Out-Null }
    $running.WaitForExit()
}
Start-Sleep 2   # For Windows to let go of the files.

Uninstall $app
Write-Output "Installs for one user, runs and uninstalls."
