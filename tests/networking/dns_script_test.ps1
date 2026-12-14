# Runs scripts/dns.ps1 against stand-in cmdlets; it never touches real network settings.
$ErrorActionPreference = 'Stop'
$script = Join-Path $PSScriptRoot '../../scripts/dns.ps1'
$backup = Join-Path ([IO.Path]::GetTempPath()) "pb-dns-$PID.json"

function Get-Service { [pscustomobject]@{ Status = 'Running' } }
function Get-NetAdapter { param([switch]$Physical, [switch]$IncludeHidden)
    [pscustomobject]@{ Name = 'Ethernet'; InterfaceGuid = '{A}'; ifIndex = 1; Status = 'Up' }
    [pscustomobject]@{ Name = 'Wi-Fi'; InterfaceGuid = '{B}'; ifIndex = 2; Status = 'Up' } }
function Get-ItemProperty { param($Path, $ErrorAction)
    if ($Path -like '*Tcpip\*{B}') { [pscustomobject]@{ NameServer = '9.9.9.9,1.1.1.1' } } }
function Set-DnsClientServerAddress { param($InterfaceIndex, $ServerAddresses, [switch]$ResetServerAddresses)
    if ($global:failIndex -eq $InterfaceIndex -and $ServerAddresses -contains '127.0.0.1') { throw 'simulated failure' }
    $global:dns[$InterfaceIndex] = if ($ResetServerAddresses) { 'dhcp' } else { $ServerAddresses -join ',' } }
function Resolve-DnsName { param($Name, $Server, [switch]$DnsOnly, [switch]$NoHostsFile)
    if ($global:proxyDown) { throw 'timeout' } }
function Clear-DnsClientCache {}

function Check($condition, $message) { if (-not $condition) { throw "FAILED: $message" }; "ok  $message" }
function Invoke-Script($action) { try { & $script $action -BackupPath $backup | Out-Null; $true } catch { $false } }
function Reset-State { $global:dns = @{ 1 = 'dhcp'; 2 = '9.9.9.9,1.1.1.1' }; $global:failIndex = 0; $global:proxyDown = $false
    Remove-Item $backup -ErrorAction SilentlyContinue }

Reset-State
Check (Invoke-Script enable) 'enable succeeds'
Check ($global:dns[1] -eq '127.0.0.1,::1' -and $global:dns[2] -eq '127.0.0.1,::1') 'both adapters switched'
Check (-not (Invoke-Script enable)) 'second enable refused, backup kept'
Check (Invoke-Script disable) 'disable succeeds'
Check ($global:dns[1] -eq 'dhcp' -and $global:dns[2] -eq '9.9.9.9,1.1.1.1') 'DHCP and static settings restored'
Check (-not (Test-Path $backup)) 'backup removed'

Reset-State; $global:proxyDown = $true
Check (-not (Invoke-Script enable)) 'enable refused when proxy is down'
Check ($global:dns[1] -eq 'dhcp' -and -not (Test-Path $backup)) 'nothing changed'

Reset-State; $global:failIndex = 2
Check (-not (Invoke-Script enable)) 'partial failure reported'
Check ($global:dns[1] -eq 'dhcp' -and $global:dns[2] -eq '9.9.9.9,1.1.1.1') 'partial change rolled back'
Remove-Item $backup -ErrorAction SilentlyContinue
