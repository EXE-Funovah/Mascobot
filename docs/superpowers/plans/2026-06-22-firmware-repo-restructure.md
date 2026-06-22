# Firmware Repo Restructure Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Reorganize the Mascobot repo so each firmware lives under a clear role-based folder while keeping all current firmware history and removing the obsolete speaker test project.

**Architecture:** Keep `docs/` at repo root, create a new `firmware/` area, and move the active EYE and MK101 firmware plus the old all-in-one root firmware into role-based subfolders. Update command comments and active docs so future testing uses the new paths instead of the old `eyetest` / `screentest` names.

**Tech Stack:** PlatformIO, C++, Markdown, PowerShell file moves.

---

### Task 1: Create the new firmware folder layout

**Files:**
- Create: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\README.md`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\eyetest\**`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\screentest\**`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\platformio.ini`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\src\**`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\include\**`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\lib\**`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\test\**`

- [x] Move `eyetest/` to `firmware/eye-ai/`.
- [x] Move `screentest/` to `firmware/main-face-speaker/`.
- [x] Move the old root PlatformIO firmware (`platformio.ini`, `src/`, `include/`, `lib/`, `test/`) to `firmware/legacy-root-bot/`.
- [x] Delete `speakertest/`.
- [x] Add a short `firmware/README.md` explaining each firmware folder.

### Task 2: Update active readmes and command comments

**Files:**
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\eye-ai\README.md`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\eye-ai\platformio.ini`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\main-face-speaker\platformio.ini`

- [x] Rewrite command examples from `eyetest` / `screentest` to the new `firmware/...` paths.
- [x] Make the active firmware names serious and role-based in comments/readme text.

### Task 3: Update current project docs to point at the new structure

**Files:**
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\docs\ai\robot-build-context-2026-06-12.md`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\docs\superpowers\specs\2026-06-15-live-audio-relay-design.md`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\docs\superpowers\plans\2026-06-15-live-audio-relay-implementation.md`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\docs\superpowers\plans\2026-06-18-direct-openai-live-hookup.md`

- [x] Replace active-path references from `eyetest` / `screentest` to `firmware/eye-ai` / `firmware/main-face-speaker`.
- [x] Mark the old all-in-one firmware as legacy when mentioned.

### Task 4: Verify the reorganized repo still builds

**Files:**
- Test: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\eye-ai`
- Test: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\main-face-speaker`

- [x] Compile `firmware/eye-ai`.
- [x] Compile `firmware/main-face-speaker`.
- [x] Confirm the repo tree looks correct after the moves.
