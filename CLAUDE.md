\# UnityCore — Project Instructions



\## Project Overview

UnityCore is a standalone native C++ client extension

for Unity Project.



The project uses CMake, Win32 builds, native asset

management, and automated regression testing.



\## Repository Structure

\- src/ — Core implementation

\- tests/ — Automated regression tests

\- docs/ — Architecture, specifications, and phase reports

\- tools/ — Development and administrative utilities

\- third\_party/ — External dependencies

\- build/ — Generated build artifacts

\- CMakeLists.txt — Build configuration



\## Development State

\- Git HEAD currently represents Phase 2.

\- The working tree contains subsequent development phases.

\- Uncommitted changes must be preserved.

\- Phase completion must be verified against implementation

&#x20; reports and actual source code.

\- Do not assume Git HEAD represents the latest implementation.



\## Context Management

\- Use targeted file and symbol searches.

\- Prefer Serena for supported semantic navigation.

\- Do not scan build/ or third\_party/ unnecessarily.

\- Read only documentation relevant to the current task.

\- Do not repeatedly read unchanged files.

\- Avoid unnecessary parallel agents.

\- Use Context7 only when external documentation is required.



\## Development Workflow

1\. Inspect the relevant implementation and phase report.

2\. Identify dependencies, constraints, and blockers.

3\. Establish acceptance criteria.

4\. Implement minimal, maintainable changes.

5\. Execute relevant builds and regression tests.

6\. Document verification results and remaining risks.



\## Engineering Constraints

\- Preserve standalone operation and existing compatibility.

\- Preserve existing asset validation and integrity controls.

\- Maintain separation between development and production.

\- Do not introduce undocumented runtime assumptions.

\- Do not bypass compatibility or integrity checks.

\- Do not modify unrelated components.

\- Do not introduce new dependencies without justification.



\## Git Policy

\- Preserve existing tracked and untracked changes.

\- Never discard existing user modifications.

\- Do not commit, push, reset, clean, or rewrite history

&#x20; without explicit user approval.

\- Review the relevant diff before making changes.



\## Verification

\- Verify actual build configurations before executing builds.

\- Run relevant regression tests.

\- Distinguish offline verification from runtime verification.

\- Never claim unexecuted tests passed.

\- Treat unresolved compatibility issues as blockers.

\- Do not declare production readiness without evidence.



\## Documentation

Use relevant existing reports as development references:



\- PHASE3A\_DESIGN.md

\- PHASE3B\_NATIVE\_REPORT.md

\- PHASE3B\_OFFLINE\_REPORT.md

\- docs/phase4c-acceptance.md

\- docs/phase5a-implementation-plan.md

\- docs/phase5a1-implementation-report.md

\- docs/phase5a2-implementation-report.md

\- docs/runtime-readiness-handover.md



Do not assume reports are current without checking

the relevant implementation.



\## Completion Report

For substantial tasks, provide:

\- Phase and objective

\- Status: PASS / PARTIAL / BLOCKED

\- Files changed

\- Implementation summary

\- Build and regression results

\- Compatibility and integrity assessment

\- Remaining blockers

\- GO / NO-GO recommendation

\- Recommended next step



\## Communication

\- Communicate with the user in Indonesian.

\- Write code and technical documentation in English.

\- Keep responses concise and evidence-based.



