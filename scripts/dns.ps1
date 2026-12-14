# Run enable and disable from an elevated prompt; without it they fail.
<#
.SYNOPSIS
Points physical adapters at the PornBlock proxy (enable) or restores their previous DNS settings (disable).
#>
param(
    [Parameter(Mandatory)][ValidateSet('enable', 'disable', 'status')][string]$Action,
    [string]$BackupPath = "$env:ProgramData\PornBlock\dns-backup.json",
    [string]$ProbeName = 'example.org'
)
$ErrorActionPreference = 'Stop'

# The registry NameServer value is empty when DNS comes from DHCP.
function Get-StaticServers([string]$Stack, [string]$Guid) {
    $key = "HKLM:\SYSTEM\CurrentControlSet\Services\$Stack\Parameters\Interfaces\$Guid"
    $item = Get-ItemProperty -Path $key -ErrorAction SilentlyContinue
    if ($item -and $item.NameServer) { $item.NameServer -split '[ ,]+' | Where-Object { $_ } }
}

function Test-Proxy([string]$Server) {
    try { Resolve-DnsName -Name $ProbeName -Server $Server -DnsOnly -NoHostsFile | Out-Null; $true }
    catch { $false }
}

function Restore-Dns {
    $saved = Get-Content -LiteralPath $BackupPath -Raw | ConvertFrom-Json
    $left = @()
    foreach ($entry in @($saved)) {
        try {
            $adapter = Get-NetAdapter -IncludeHidden | Where-Object { $_.InterfaceGuid -eq $entry.Guid }
            if (-not $adapter) { throw 'adapter not present' }
            Set-DnsClientServerAddress -InterfaceIndex $adapter.ifIndex -ResetServerAddresses
            $servers = @($entry.Servers | Where-Object { $_ })
            if ($servers.Count) { Set-DnsClientServerAddress -InterfaceIndex $adapter.ifIndex -ServerAddresses $servers }
        } catch {
            Write-Warning "Could not restore $($entry.Name): $_"
            $left += $entry
        }
    }
    Clear-DnsClientCache
    if ($left.Count) {
        ConvertTo-Json -InputObject @($left) -Depth 4 | Set-Content -LiteralPath $BackupPath
        throw "Some adapters were not restored. They remain listed in $BackupPath"
    }
    Remove-Item -LiteralPath $BackupPath
}

switch ($Action) {
    'status' {
        "Switched by PornBlock: $(Test-Path -LiteralPath $BackupPath)"
        Get-NetAdapter -Physical | ForEach-Object {
            $servers = (Get-DnsClientServerAddress -InterfaceIndex $_.ifIndex).ServerAddresses
            "$($_.Name): $($servers -join ', ')"
        }
    }
    'disable' {
        if (-not (Test-Path -LiteralPath $BackupPath)) { 'Nothing to restore.'; return }
        Restore-Dns
        'Previous DNS settings restored.'
    }
    'enable' {
        if (Test-Path -LiteralPath $BackupPath) { throw 'Already enabled. Run disable first.' }
        if ((Get-Service -Name PornBlock).Status -ne 'Running') { throw 'The PornBlock service is not running.' }
        if (-not (Test-Proxy '127.0.0.1')) { throw 'The proxy did not resolve a test name. Nothing was changed.' }
        $local = @('127.0.0.1')
        if (Test-Proxy '::1') { $local += '::1' } else { Write-Warning 'No IPv6 proxy. IPv6 DNS servers may bypass filtering.' }

        $adapters = @(Get-NetAdapter -Physical | Where-Object { $_.Status -eq 'Up' })
        if (-not $adapters.Count) { throw 'No connected physical adapter found.' }
        $backup = @($adapters | ForEach-Object {
            [pscustomobject]@{
                Name    = $_.Name
                Guid    = $_.InterfaceGuid
                Servers = @(Get-StaticServers 'Tcpip' $_.InterfaceGuid) + @(Get-StaticServers 'Tcpip6' $_.InterfaceGuid)
            }
        })
        # Saved before the first change, so disable can always undo.
        ConvertTo-Json -InputObject $backup -Depth 4 | Set-Content -LiteralPath $BackupPath
        try {
            foreach ($a in $adapters) { Set-DnsClientServerAddress -InterfaceIndex $a.ifIndex -ServerAddresses $local }
            Clear-DnsClientCache
            Resolve-DnsName -Name $ProbeName -DnsOnly -NoHostsFile | Out-Null
        } catch {
            $reason = $_
            Restore-Dns
            throw "Enable failed and settings were restored: $reason"
        }
        "DNS filtering enabled on: $($adapters.Name -join ', ')"
    }
}
