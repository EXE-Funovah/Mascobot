# Direct OpenAI Live Hookup Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the temporary backend eye->main audio relay with a direct backend-owned OpenAI Realtime voice loop, while preserving the working MK101 playback path and adding local EYE VAD + clean-mode mic mute.

**Architecture:** The backend owns one Realtime WebSocket session per Mascobot live session and bridges EYE uplink PCM into OpenAI via `input_audio_buffer.append`, then forwards assistant audio deltas back to MK101 as binary PCM frames. The EYE board applies the original Mascobot local VAD windowing logic so only speech windows (with preroll and trailing silence) are sent upstream; while the assistant is speaking, the backend sends a text control event to mute EYE uplink.

**Tech Stack:** TypeScript, Express, ws, Node test runner, Arduino/PlatformIO, ESP32 WebSocketsClient, ESP32 I2S.

---

### Task 1: Backend Realtime bridge service

**Files:**
- Create: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\src\services\mascobot-openai-realtime.service.ts`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\src\types\mascobot.types.ts`
- Test: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\tests\mascobot-openai-realtime.service.test.js`

- [ ] Add Mascobot live control/event/session types for `peer_ready`, `peer_waiting`, `mute_input`, `unmute_input`, `listening`, `thinking`, `speaking`.
- [ ] Add a backend bridge service that owns session peer state plus one upstream OpenAI Realtime WebSocket connection per `sessionId`.
- [ ] Send `input_audio_buffer.append` with Base64 PCM16 chunks to OpenAI, and forward assistant audio deltas back to MK101 as binary PCM.
- [ ] Emit text control events to EYE for clean mode mute/unmute and to both peers for session state/debug.
- [ ] Add focused tests for peer readiness, mute transitions, and assistant audio forwarding.

### Task 2: Wire backend app/controller to the new bridge

**Files:**
- Modify: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\src\controllers\mascobot.controller.ts`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\src\app.ts`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\.env.example`

- [ ] Swap the current direct relay instance for the OpenAI bridge service.
- [ ] Keep the existing ESP websocket route shape so firmware URLs do not change.
- [ ] Add env documentation for direct bot bridge mode and any VAD tuning knobs used by the backend.

### Task 3: Restore original Mascobot local VAD on EYE

**Files:**
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\eye-ai\src\main.cpp`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\eye-ai\platformio.ini`

- [ ] Replace always-on raw chunk sending with a two-state local VAD loop modeled on the original `Mascobot\src\AudioTask.cpp` constants and flow.
- [ ] Keep preroll, trailing silence, and max-duration behavior so OpenAI server VAD receives complete speech windows.
- [ ] Parse backend text events and obey `mute_input` / `unmute_input` in clean mode.
- [ ] Preserve current Wi-Fi and websocket reconnect behavior.

### Task 4: Verify end-to-end build safety

**Files:**
- Test: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\tests\*.test.js`
- Test: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\eye-ai`
- Test: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\main-face-speaker`

- [ ] Run backend build.
- [ ] Run backend tests.
- [ ] Compile `firmware/eye-ai`.
- [ ] Re-compile `firmware/main-face-speaker` to ensure the existing playback path still builds against the new text/binary behavior.


