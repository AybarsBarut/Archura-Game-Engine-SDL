# Security Policy

## Supported Versions

Archura Game Engine is in active development. Security fixes target the `main` branch and current 1.0.x revisions.

| Version | Supported | Notes |
| --- | --- | --- |
| `main` | Yes | Active development and stabilization |
| 1.0.x | Yes | Supported release line |
| < 1.0 | No | Unsupported |

## Reporting a Vulnerability

We take security vulnerabilities seriously, especially in `src/network/`, `src/server/`, `src/core/ProjectSerializer.cpp`, `src/core/GameSaveManager.cpp`, and `tools/package_game.py`.

If you discover a security vulnerability, **do not** open a public GitHub issue.

Instead, report it privately via **GitHub Security Advisories** on the repository's **Security** tab (`https://github.com/AybarsBarut/Archura-Game-Engine-SDL/security/advisories/new`).

### What to Include

- Affected module/file and commit hash or version.
- Minimal reproduction steps, malformed input/packet trace, or relevant `crash_log.txt` / `startup_log.txt` excerpts (redact any local environment details).
- Observed impact (crash, out-of-bounds access, path traversal, denial of service, or unintended privilege/state mutation).

### Response Expectations

- Initial acknowledgment within 48 hours.
- Assessment of severity and affected scope in `src/network/`, `src/server/`, or serialization/packaging paths.
- Coordinated fix and release note credit (if requested) prior to public disclosure.
