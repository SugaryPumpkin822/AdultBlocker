# Development rules
1. No stubs, empty implementations, TODO substitutes or fake success values.
2. Never claim something works without testing it. Report blockers exactly.
3. Never silently swallow exceptions.
4. No unused modules, duplicated functionality or unjustified dependencies.
5. Inspect related files before editing; do not break existing behavior.
6. Build and run tests after significant changes.
7. Document public interfaces; clean up resources; validate external input; consider thread safety.
8. Preserve backward compatibility. Released migrations are never edited; add a new one.
A feature is complete only when implemented, compiled, tested, integrated and documented.

## Chrome extension and Native Messaging
- Manifest V3, minimal permissions, no content scripts or remote code; read the tab URL only on user action.
- The host validates every message and size limit and allows only the PornBlock extension ID.
- No listening network ports. A report never blocks a domain without explicit approval.

## Networking and gaming
- No HTTPS interception, root certificates, game injection or hooking, or signature-enforcement bypass.
