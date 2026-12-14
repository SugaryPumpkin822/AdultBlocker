# Builds, tests and zips a release into dist\. Use -SkipBuild to package an existing build.
param([switch]$SkipBuild)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $SkipBuild) {
    & cmd /c "`"$root\tools\test.bat`" release"
    if ($LASTEXITCODE -ne 0) { throw 'Build or tests failed; nothing was packaged.' }
}
$built = Join-Path $root 'build/Release'
$out = Join-Path $root 'dist/PornBlock-0.1.0'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Force "$out/bin", "$out/scripts" | Out-Null
foreach ($f in 'pornblockd.exe', 'PornBlock.exe', 'PornBlockDashboard.exe', 'pornblock-host.exe', 'onnxruntime.dll', 'domain_classifier.onnx') {
    Copy-Item (Join-Path $built $f) "$out/bin"
}
Get-ChildItem $built -Filter 'onnxruntime_providers_*.dll' | Copy-Item -Destination "$out/bin"
Copy-Item "$root/scripts/install.ps1", "$root/scripts/dns.ps1", "$root/scripts/perf.ps1" "$out/scripts"
Copy-Item "$root/install.bat", "$root/uninstall.bat", "$root/README.md" $out
Copy-Item "$root/chrome-extension", "$root/docs" $out -Recurse
Copy-Item "$root/ai/models/ATTRIBUTION.txt" $out
Compress-Archive -Path $out -DestinationPath "$out.zip" -Force
"Created $out.zip"
