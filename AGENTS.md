# NeoSniffer — Agent Guidelines

## Product identity

NeoSniffer is a lightweight, fast, reliable, modern native Windows disk-space analyzer. Its defining qualities are responsiveness, portability, clarity, high information density, and low resource overhead.

Prefer meaningful product improvements over feature accumulation.

## Non-negotiable engineering constraints

- C++20, native Win32, Direct2D and DirectWrite.
- Preserve the GDI fallback.
- Support Windows 10/11, x64 and ARM64.
- Preserve portable, single-file GUI distribution and the sub-1 MB executable target.
- No unnecessary third-party runtime dependencies.
- Keep GUI and MCP responsibilities separate.
- Preserve compatibility unless a breaking change is explicitly approved.
- Never perform destructive filesystem operations on real user data during testing.

## UX principles

- Immediate feedback, predictable interactions, and consistent behavior.
- Prefer native Windows conventions when appropriate.
- Use animation to communicate spatial and state changes, not decoration.
- Design for both high-refresh-rate displays and low-end hardware.
- Keep high-frequency actions visible and progressively disclose low-frequency actions.
- Maintain consistent control states, typography, spacing, colors, and DPI behavior.
- Clearly distinguish logical size, allocated size, volume capacity, free space, and unknown space.

## Implementation principles

- Prefer the simplest solution that satisfies the real requirement.
- Do not introduce generic frameworks or abstractions without demonstrated need.
- Keep rendering, data, state transitions, and filesystem operations appropriately separated.
- Keep blocking I/O and expensive operations away from the UI thread.
- Ensure rendering and hit testing use consistent geometry.
- Preserve explicit ownership and resource lifetimes.
- Avoid speculative optimization; measure before optimizing.

## Autonomous work

Agents are encouraged to explore the application, identify unreported issues, propose improvements, and implement small, evidence-backed changes.

The user's examples are starting points, not necessarily an exhaustive issue list.

Use independent judgment, but avoid expanding the scope into unrelated features or architectural rewrites.

## Verification

- Build and run relevant tests after changes.
- Use real GUI interaction and screenshots when available.
- Validate both rendering backends for affected UI behavior.
- Consider keyboard input, rapid repeated actions, cancellation, multiple tabs, DPI, language, themes, and exceptional states.
- Add regression tests for confirmed defects whenever practical.
- Track executable size and performance regressions for relevant changes.
- Explicitly report tests that could not be executed.

A successful build is necessary but does not establish product quality.

## Documentation

Current documentation must describe the actual implementation:

- [README.md](README.md) / [README_CN.md](README_CN.md): end-user overview (keep English and Chinese synchronized).
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): current module structure, rendering backends, scanning engines, and concurrency model.
- [docs/DESIGN.md](docs/DESIGN.md): product positioning, UI/interaction conventions, view states, and space accounting semantics.
- [docs/FORMATS.md](docs/FORMATS.md): Filter DSL, Export Template DSL, snapshot formats, configuration XML, and GUI CLI.
- [docs/MCP.md](docs/MCP.md): `NeoSniffer.Mcp.exe` stdio JSON-RPC 2.0 protocol and tool reference.
- [docs/TESTING.md](docs/TESTING.md): build commands, automated test suites, GUI dogfooding, and manual verification boundaries.

Historical investigations, old reviews, and superseded design decisions belong in [docs/archive/](docs/archive/) and must not be treated as current requirements.

Update existing relevant documents when behavior changes instead of generating redundant progress reports. Keep public docs free of private paths, temporary scratch notes, and unverified performance claims.

Write GitHub Release notes in English first, followed by Simplified Chinese. Use short `Add:`, `Change:`, and `Fix:` prefixes, and link to the version's entry in `CHANGELOG.md`.

## Completion

Report meaningful changes, evidence, verification results, remaining risks, and trade-offs.

Stop when the stated product goal is met or further changes have diminishing returns. Do not make changes solely to demonstrate activity.
