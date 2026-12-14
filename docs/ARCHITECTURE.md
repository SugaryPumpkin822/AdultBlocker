# Architecture
    apps ──> core/admin ──> core/filtering ──> core/database (SQLite)
    Chrome ──> pornblock-host ──> named pipe ──> pornblockd ──> networking/dns ──> upstream
| Part | Role |
|---|---|
| pornblockd | Windows service: DNS proxy on loopback, pipe server, config reload |
| core/filtering | Allow rule, block rule, classifier, unknown setting, in that order; LRU cache |
| ai/inference | ONNX Runtime classifier, hash-checked, with a timeout watchdog |
| PornBlock.exe, dashboard | Same administrative commands, direct database access, elevated |
| pornblock-host | Relays status, check and report from the extension |
