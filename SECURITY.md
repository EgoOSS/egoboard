# Security Policy

Egoboard is a local-only clipboard history manager for KDE Plasma. It stores clipboard history in a local SQLite database at `~/.local/share/egoboard/history.db`. It has no accounts, no telemetry, and no network listeners. It sends no data over a network.

Because a clipboard can contain passwords, tokens, and other secrets, a vulnerability in Egoboard can expose sensitive data. Treat reports in this area with the highest priority.

## Supported versions

Egoboard is pre-1.0. Only the latest 0.2.x release receives security fixes.

| Version | Supported |
| --- | --- |
| 0.2.x (latest release) | Yes |
| Unreleased `main` | Best effort — fixes land here first |
| Older than 0.2.0 | No |

If you use an unsupported version, upgrade to the latest release before you report a problem. Maintainers may ask you to confirm the report on a supported version.

Security fixes are released as a new 0.2.x release. They are not backported to older releases.

## Reporting a vulnerability

Do not open a public GitHub issue for a security problem. Do not post exploit details, proof-of-concept code, or sensitive data in a public issue, pull request, or discussion.

Report privately through GitHub Private Vulnerability Reporting:

1. Go to the [Security advisories page](https://github.com/alptekinege/egoboard/security/advisories) for this repository.
2. Select **Report a vulnerability**.
3. Complete the form with the details below.

This channel keeps the report private until a coordinated disclosure is agreed.

### What to include

Include as much of this information as you can:

- the Egoboard version and commit
- your distribution and version
- whether you run X11 or Wayland
- your Qt and KDE Frameworks versions
- a description of the problem and its security impact
- step-by-step instructions to reproduce the problem
- a minimal, sanitised proof of concept, if you have one
- any related files, logs, or database details, with secrets removed

Use synthetic test data only. Never include real passwords, tokens, clipboard history, or a real `history.db`. Remove secrets from every file before you attach it.

### Scope

In scope:

- disclosure of clipboard contents stored by Egoboard
- bypass of sensitive-data detection, per-app ignore lists, or screen-sharing protections
- SQL injection and unsafe SQL handling
- path traversal or arbitrary file read or write through import, export, backup, or restore
- bypass of optional SQLCipher encryption, or exposure of the KWallet-held key
- unsafe parsing of imported files, including JSON, Klipper, and CopyQ `.cpq` exports
- privilege escalation or code execution caused by Egoboard

Out of scope:

- a vulnerability only in a third-party dependency, with no Egoboard-specific impact — report it to that project first
- an issue that needs physical access to an unlocked account, with no further impact
- missing hardening in general, with no exploitable path
- behaviour in an unsupported version

If you are not sure whether an issue is in scope, report it privately. It is better to ask than to post it in public.

## Response timelines

Egoboard is maintained by volunteers. The timelines below are targets, not guarantees. A target counts business days.

| Stage | Target |
| --- | --- |
| Acknowledgement of your report | Within 3 business days |
| Initial triage and severity assessment | Within 7 business days |
| Fix, mitigation plan, or reason for rejection | Within 14 business days of triage |
| Released fix for a critical issue | Aim for within 30 days of a validated report |

You will receive updates on the private advisory thread. If a target date slips, maintainers will tell you the new date and the reason.

Severity guides priority. A problem that exposes clipboard contents, encryption keys, or stored secrets is treated as critical.

## Coordinated disclosure policy

We follow coordinated disclosure. The goal is to release a fix before public details help attackers.

1. Report the problem privately, using the channel above.
2. Do not disclose the problem, exploit code, or test data in public before a fix is released.
3. Maintainers validate the report, develop a fix, and prepare a release and a GitHub Security Advisory.
4. Maintainers may ask you to keep the report embargoed for up to 90 days from acknowledgement. The embargo ends earlier when a fix is released.
5. Before public disclosure, maintainers will notify you of the release date and the advisory text.
6. After the fix is released, the advisory is published. You may then disclose your findings, within the limits of personal data and third-party secrets.

If maintainers do not respond within the timelines above, contact them through a new private advisory. Wait for a response before you disclose.

Do not test against systems, accounts, databases, or clipboard data that you do not own. Use a test system and synthetic data.

## Credit

We credit reporters in the published security advisory, unless you ask us not to. Tell us your preferred name and link, if any, in your report.

## Contact

Use GitHub Private Vulnerability Reporting only. There is no separate security email address for this project.

For non-security bugs and features, use the normal public issue tracker.
