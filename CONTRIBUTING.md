# Contributing to Archura Engine

Thank you for contributing to Archura Game Engine SDL (`AybarsBarut/Archura-Game-Engine-SDL`).

## How to Contribute

### Reporting Bugs

1. Check existing GitHub Issues and Discussions before opening a new report.
2. Provide a clear title, exact reproduction steps, platform/compiler details, and relevant `crash_log.txt` or `startup_log.txt` output.
3. For security issues (network, server, serialization, or packaging), follow [SECURITY.md](SECURITY.md) instead of filing a public issue.

### Pull Requests

1. Keep changes focused and reversible; do not mix unrelated refactors with bug fixes or features.
2. Add regression tests for behavior changes (`tests/`).
3. Do not modify `external/` unless explicitly required and documented as a separate change.
4. Ensure relevant builds and tests pass before submitting:

```powershell
# Windows full desktop validation (Debug + Release)
python tools/validate_local.py

# Windows native contracts (no graphical runtime)
python tools/validate_local.py --profile contracts

# SDK-free game loop contract
python tools/validate_local.py --profile loop
```

On Linux, use the headless presets (`cmake --preset linux-headless-debug` / `linux-headless-release`) or `ARCHURA_LOOP_TESTS_ONLY=ON`.

## Styleguides

### Git Commit Messages

- Use present tense and imperative mood (e.g., `Add physics benchmark`, `Fix ramp normal selection`).
- Keep the subject line at 72 characters or fewer.
- Do not use emojis in commit messages, code, comments, or documentation.

### C++ Styleguide

- **Standard:** C++17. Format according to `.clang-format` (4-space indentation).
- **Naming:**
  - Classes/Structs/Functions: `PascalCase` (`RenderSystem`, `Update()`)
  - Member variables: `m_PascalCase` (`m_WindowWidth`)
  - Local variables: `camelCase` (`deltaTime`)
  - Namespace: `Archura`
- **Headers:** Use `#pragma once`.
- **Lifetime & Ownership:** Use `EntityHandle` (generation-checked) for long-lived entity references instead of raw `Entity*`/`EntityID`. Prefer smart pointers (`std::unique_ptr`, `std::shared_ptr`) for owned resources.

### C# Styleguide (`ScriptCore`)

- Follow standard Microsoft C# conventions (`PascalCase` types/methods/properties, `_camelCase` private fields).
- Scripts inherit from `ScriptCore` base classes (e.g., `Entity`).
