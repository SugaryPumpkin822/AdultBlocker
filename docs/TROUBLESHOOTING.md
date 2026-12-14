# Troubleshooting
| Symptom | Action (administrator PowerShell) |
|---|---|
| Nothing resolves | `& "$env:ProgramFiles\PornBlock\pornblockd.exe" wfp off` then `& "$env:ProgramFiles\PornBlock\dns.ps1" disable` |
| Still nothing | `Set-DnsClientServerAddress -InterfaceAlias "Ethernet" -ResetServerAddresses` |
| Service will not start | Read `%ProgramData%\PornBlock\logs\pornblock.log`; check that nothing else uses port 53 |
| A site or game is blocked | `PornBlock diagnose`, then `PornBlock allowlist add NAME` |
| Sites are not blocked | Disable browser secure DNS and VPNs; `ipconfig /flushdns` |
