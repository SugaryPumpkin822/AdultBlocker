# PornBlock
**Version 0.1. Service, dashboard, CLI, classifier and Chrome extension. Not yet verified on a live Windows install.**

Build and test (Windows, VS with C++ workload, CMake 3.25+, Git): `tools\test.bat release`
Pinned: spdlog 1.15.3, nlohmann/json 3.12.0, GoogleTest 1.17.0, SQLite 3.54.0.

## Install
Double-click `install.bat` and approve the administrator prompt. It builds, installs the service, dashboard,
command-line tool and native messaging host, then asks whether to import the blocklist and whether to filter the whole PC.
`uninstall.bat` restores DNS settings and removes the program; rules and logs stay in `%ProgramData%\PornBlock`.

## Use
- Start menu > PornBlock: dashboard (rules, report review, logs, settings).
- `& "$env:ProgramFiles\PornBlock\PornBlock.exe" help` from an administrator prompt.
- Filter the whole PC or undo it: `dns.ps1 enable` / `disable` in the install folder. Only adapters connected at the time are switched.
  If the service is stopped while enabled, names will not resolve until you run `disable`.

## Chrome extension
`chrome://extensions` > Developer mode > Load unpacked > `C:\Program Files\PornBlock\chrome-extension`.
The installer registers the native messaging host under
`HKLM\SOFTWARE\Google\Chrome\NativeMessagingHosts\com.pornblock.host`; uninstalling removes it.
It is not published in the Chrome Web Store. Reports wait for review and never block by themselves.
Extension tests: `node --test chrome-extension/tests/validation.test.js`

## Blocklist and classifier
See `docs/AI.md` to import 4.6 million adult domains and for the classifier (ONNX Runtime 1.22.0; `ai_action` is `review` or `block`).

## Limits
DNS-over-HTTPS, DNS-over-TLS, VPNs and proxies bypass this filter. Only direct lookup names are checked, not CNAME targets.

## More
Documentation is in `docs/`. `tools\package.bat` tests and zips a release. `PornBlock help` lists diagnostics, game check, benchmark and settings.

## Not verified
Real-game compatibility, the WFP rules, CUDA inference, and the installer, service and extension on a live PC.
No LICENSE has been chosen. Database schema is at version 1, so there are no upgrade migrations yet.
