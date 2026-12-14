# Installs (or removes with -Uninstall) PornBlock. Run through install.bat / uninstall.bat.
param([switch]$Uninstall, [switch]$SkipBuild)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$dest = Join-Path $env:ProgramFiles 'PornBlock'
$data = Join-Path $env:ProgramData 'PornBlock'
$hostKey = 'HKLM:\SOFTWARE\Google\Chrome\NativeMessagingHosts\com.pornblock.host'
$shortcut = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\PornBlock.lnk'

function Invoke-Native([string]$What, [scriptblock]$Command) {
    & $Command
    if ($LASTEXITCODE -ne 0) { throw "$What failed (exit code $LASTEXITCODE)" }
}
function Stop-PornBlock {
    Get-Process PornBlockDashboard, pornblock-host -ErrorAction SilentlyContinue | Stop-Process -Force
    $service = Get-Service PornBlock -ErrorAction SilentlyContinue
    if ($service -and $service.Status -ne 'Stopped') { Stop-Service PornBlock; $service.WaitForStatus('Stopped', '00:00:30') }
}

try {
    if ($Uninstall) {
        if (Test-Path (Join-Path $data 'dns-backup.json')) { & (Join-Path $PSScriptRoot 'dns.ps1') disable }
        Get-Process PornBlockDashboard, pornblock-host -ErrorAction SilentlyContinue | Stop-Process -Force
        if (Get-Service PornBlock -ErrorAction SilentlyContinue) { Invoke-Native 'Service removal' { & "$dest\pornblockd.exe" uninstall } }
        Start-Sleep -Seconds 2
        Remove-Item $hostKey, $shortcut -Force -ErrorAction SilentlyContinue
        if (Test-Path $dest) { Remove-Item $dest -Recurse -Force }
        "PornBlock removed. Rules and logs are kept in $data"
        exit 0
    }

    # A packaged release carries its binaries in bin\ and needs no compiler.
    $built = Join-Path $root 'bin'
    if (-not (Test-Path "$built\pornblockd.exe")) {
        if (-not $SkipBuild) { Invoke-Native 'Build' { & cmd /c "`"$root\tools\build.bat`" release" } }
        $built = Join-Path $root 'build\Release'
    }
    $files = 'pornblockd.exe', 'PornBlock.exe', 'PornBlockDashboard.exe', 'pornblock-host.exe', 'onnxruntime.dll', 'domain_classifier.onnx'
    foreach ($f in $files) { if (-not (Test-Path "$built\$f")) { throw "Missing build output: $f" } }

    Stop-PornBlock
    New-Item -ItemType Directory -Force $dest | Out-Null
    foreach ($f in $files) { Copy-Item "$built\$f" $dest -Force }
    Copy-Item "$built\*.dll" $dest -Force
    Copy-Item "$PSScriptRoot\dns.ps1" $dest -Force
    if (Test-Path "$dest\chrome-extension") { Remove-Item "$dest\chrome-extension" -Recurse -Force }
    Copy-Item "$root\chrome-extension" $dest -Recurse
    Remove-Item "$dest\chrome-extension\tests", "$dest\chrome-extension\native-messaging" -Recurse -Force
    Invoke-Native 'Service install' { & "$dest\pornblockd.exe" install }

    $id = (Get-Content "$root\chrome-extension\extension-id.txt").Trim()
    $manifest = @{ name = 'com.pornblock.host'; description = 'PornBlock'; path = "$dest\pornblock-host.exe"
                   type = 'stdio'; allowed_origins = @("chrome-extension://$id/") }
    # Written without a byte order mark, which Chrome would reject.
    [IO.File]::WriteAllText("$dest\com.pornblock.host.json", (ConvertTo-Json $manifest))
    New-Item -Path $hostKey -Force | Out-Null
    Set-Item -Path $hostKey -Value "$dest\com.pornblock.host.json"

    $link = (New-Object -ComObject WScript.Shell).CreateShortcut($shortcut)
    $link.TargetPath = "$dest\PornBlockDashboard.exe"
    $link.Save()

    if ((Read-Host 'Download and import the UT1 adult blocklist (about 4.6 million domains, CC BY-SA 4.0)? [Y/n]') -ne 'n') {
        $list = Join-Path $env:TEMP "pornblock-ut1-$PID"
        Invoke-Native 'git init' { git init -q $list }
        Invoke-Native 'Download' { git -C $list fetch -q --depth 1 https://github.com/olbat/ut1-blacklists 03501c64d230df9d84124176558d758351027be1 }
        Invoke-Native 'Checkout' { git -C $list checkout -q FETCH_HEAD }
        foreach ($part in Get-ChildItem "$list\blacklists\adult\domains*") {
            Invoke-Native 'Import' { & "$dest\PornBlock.exe" blocklist import $part.FullName }
        }
        Remove-Item $list -Recurse -Force
    }
    if ((Read-Host 'Filter this whole PC now by changing adapter DNS? [y/N]') -eq 'y') {
        if (-not (Test-Path (Join-Path $data 'dns-backup.json'))) {
            Start-Sleep -Seconds 5
            & "$dest\dns.ps1" enable
        }
    }
    "`nInstalled to $dest. Open PornBlock from the Start menu."
    "Chrome: chrome://extensions > Developer mode > Load unpacked > $dest\chrome-extension"
} catch {
    Write-Host "INSTALL FAILED: $_" -ForegroundColor Red
    exit 1
}
