# Networking
Allowed queries go unencrypted to `upstream_dns`. Blocked names get NXDOMAIN. `offline` mode sends nothing out, so no allowed name resolves.

## Optional WFP layer
`pornblockd wfp on` (administrator) blocks ports 53 and 853 to non-loopback addresses for every program except pornblockd.
Turn it on only after `dns.ps1 enable` works. It persists across reboots; `pornblockd wfp off` or uninstalling removes it.
While it is on, a stopped service means no DNS, and VPNs that need their own DNS server will fail.
It does **not** stop DNS-over-HTTPS (port 443), VPN tunnels or proxies.
Turn off "Use secure DNS" in your browsers.
