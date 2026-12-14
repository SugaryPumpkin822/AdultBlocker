# Security
- The service runs as LocalService. Its data folder allows only SYSTEM, Administrators and LocalService.
- The pipe is local only; users can request status, check a domain or submit a report. Input is size-limited and validated; open reports are capped at 1000.
- Rule changes and report approval require elevation. A report never blocks by itself.
- The model must match the SHA-256 compiled into the program.
- No HTTPS interception, certificates, injection or game hooking.

## Known limits
- An administrator can turn filtering off or uninstall. This is not tamper-proof against the machine's owner.
- LocalService is shared with other Windows services, which could therefore reach the data folder.
- The classifier diagnostics option writes visited domain names to the log.
- Binaries are not code-signed.
