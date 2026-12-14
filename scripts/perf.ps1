# Measures the installed service. Run from an administrator prompt; writes performance.txt here.
$ErrorActionPreference = 'Stop'
$cli = "$env:ProgramFiles\PornBlock\PornBlock.exe"
$process = Get-Process pornblockd
$before = $process.CPU
Start-Sleep -Seconds 30
$process.Refresh()
$names = 'github.com', 'wikipedia.org', 'store.steampowered.com', 'discord.com'
$latency = foreach ($i in 1..50) { foreach ($n in $names) {
    (Measure-Command { Resolve-DnsName $n -Server 127.0.0.1 -DnsOnly -Type A | Out-Null }).TotalMilliseconds } }
$sorted = @($latency | Sort-Object)
$report = @(
    "Date: $(Get-Date -Format s)"
    "Idle CPU seconds over 30 s: $([math]::Round($process.CPU - $before, 3))"
    "Working set MB: $([math]::Round($process.WorkingSet64 / 1MB, 1))  peak: $([math]::Round($process.PeakWorkingSet64 / 1MB, 1))"
    "Lookup ms (includes upstream and PowerShell overhead) median: $([math]::Round($sorted[[int]($sorted.Count / 2)], 2))  p95: $([math]::Round($sorted[[int]($sorted.Count * 0.95)], 2))"
    "Database MB: $([math]::Round((Get-Item "$env:ProgramData\PornBlock\pornblock.db").Length / 1MB, 1))"
    & $cli ai benchmark
    & $cli status
)
$report | Set-Content performance.txt
$report
