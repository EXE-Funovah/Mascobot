# Live Audio Relay Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build always-on live audio relay from ESP32-S3-EYE mic to MKE-K01 speaker through the backend, with no AI in the loop.

**Architecture:** Add a backend WebSocket relay keyed by session/device role, stream PCM16 mono chunks from EYE over WebSocket, and have MK101 receive binary chunks and play them directly via I2S while deriving mouth level from chunk amplitude.

**Tech Stack:** TypeScript + Express + ws (backend), Arduino C++ + WebSocketsClient + I2S (ESP32 firmware)

---

### Task 1: Backend live relay service

**Files:**
- Create: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\src\services\mascobot-live-relay.service.ts`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\tests\mascobot-gateway.service.test.js`

- [ ] **Step 1: Write the failing test**
- [ ] **Step 2: Run test to verify it fails**
- [ ] **Step 3: Implement minimal relay session registry and binary forwarding hooks**
- [ ] **Step 4: Run tests to verify they pass**
- [ ] **Step 5: Commit**

### Task 2: Backend WebSocket endpoints

**Files:**
- Modify: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\package.json`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\src\app.ts`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\.env.example`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\src\controllers\mascobot.controller.ts`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascoteach-AI-Service\src\routes\mascobot.routes.ts`

- [ ] **Step 1: Add failing backend tests for live peer readiness/relay API**
- [ ] **Step 2: Run test/build to verify failure**
- [ ] **Step 3: Add ws-based server wiring and live endpoints**
- [ ] **Step 4: Run backend build/tests**
- [ ] **Step 5: Commit**

### Task 3: ESP32-S3-EYE always-on sender

**Files:**
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\eye-ai\platformio.ini`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\eye-ai\src\main.cpp`

- [ ] **Step 1: Replace batch WAV upload flow with continuous PCM WebSocket sender**
- [ ] **Step 2: Keep reconnect logic and small fixed-size chunks only**
- [ ] **Step 3: Document session/device configuration in code comments**
- [ ] **Step 4: Verify by inspection and preserve fallback clarity**
- [ ] **Step 5: Commit**

### Task 4: MK101 live receiver

**Files:**
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\main-face-speaker\platformio.ini`
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\firmware\main-face-speaker\src\main.cpp`

- [ ] **Step 1: Replace command polling path with live WebSocket receiver mode**
- [ ] **Step 2: Feed PCM chunks directly to I2S**
- [ ] **Step 3: Derive mouthLevel from live chunk amplitude**
- [ ] **Step 4: Preserve existing TFT face + speaker setup**
- [ ] **Step 5: Commit**

### Task 5: Verification

**Files:**
- Modify: `D:\Study\SP26\EXE101\MVP\Mascobot\docs\superpowers\specs\2026-06-15-live-audio-relay-design.md` (only if design drift needs note)

- [ ] **Step 1: Run backend `npm run build`**
- [ ] **Step 2: Run backend `npm test`**
- [ ] **Step 3: Report firmware verification limits if PlatformIO is unavailable in shell**
- [ ] **Step 4: Summarize exact files changed and runtime configuration needed**


