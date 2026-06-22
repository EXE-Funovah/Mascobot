# Live Audio Relay Through Backend Design

**Date:** 2026-06-15  
**Scope:** Always-on audio relay from ESP32-S3-EYE microphone to MKE-K01 speaker through the backend, with no AI in the loop.  
**Repos involved:** `Mascobot`, `Mascoteach-AI-Service`

## Goal

Replace the current batch WAV upload + backend command polling flow with an always-on live audio relay path:

```text
ESP32-S3-EYE mic -> backend WebSocket relay -> MKE-K01 speaker
```

The purpose of this stage is to validate:

- continuous microphone capture on ESP32-S3-EYE
- low-latency relay through the backend
- real-time playback on MKE-K01
- live mouth/lip-sync driven by chunk loudness

No AI, transcription, TTS, file storage, or WAV generation is part of this stage.

## Current State

### ESP32-S3-EYE

Current firmware in `Mascobot/firmware/eye-ai/src/main.cpp`:

- records ~2.5 second WAV clips
- base64-encodes them
- uploads them over HTTP JSON

This is too high-latency for real-time lip-sync testing.

### MKE-K01

Current firmware in `Mascobot/firmware/main-face-speaker/src/main.cpp`:

- polls the backend for command JSON
- downloads test WAV files by URL
- plays WAV to MAX98357A
- drives mouth animation from WAV amplitude

This is command/file playback, not live streaming.

### Backend

Current service in `Mascoteach-AI-Service/src/services/mascobot-gateway.service.ts`:

- accepts uploaded eye audio as a batch request
- queues a command for the main ESP
- supports test WAV playback URLs

This is queue-oriented, not a live relay transport.

## Selected Approach

Use **persistent WebSocket connections** on both ESPs, with the backend acting as a relay.

### Why this approach

- much lower latency than HTTP clip upload
- keeps backend in the middle as requested
- easier to inspect/debug than direct UDP
- avoids file creation, base64, and WAV parse overhead in the hot path
- allows mouth animation to react to live chunk loudness

## Architecture

### Connections

Two persistent backend WebSocket endpoints:

```text
/ws/mascobot/live/eye/:sessionId/:deviceId
/ws/mascobot/live/main/:sessionId/:deviceId
```

### Data flow

```text
ESP32-S3-EYE
  reads continuous PCM chunks from onboard mic
  sends binary WebSocket frames to backend

Backend
  matches eye socket and main socket by sessionId
  relays binary frames immediately to connected main socket
  emits small text control events for state/peer readiness

MKE-K01
  receives binary PCM chunks
  writes them directly to I2S speaker
  computes amplitude from each chunk
  updates mouthLevel for lip sync
```

## Audio Format

Initial live test format:

```text
PCM 16-bit
mono
16 kHz
20 ms chunks
320 samples/chunk
640 bytes/chunk
```

### Rationale

- simple to generate on EYE
- simple to play on MKE-K01
- bandwidth is manageable on LAN
- enough time resolution for lip-sync testing

## Firmware Changes

### ESP32-S3-EYE (`Mascobot/firmware/eye-ai`)

Replace the current record-and-upload batch path with:

- Wi-Fi connect and reconnect logic
- persistent WebSocket client
- always-on mic capture loop
- 20 ms PCM chunk generation
- binary frame send for each chunk

Behavior rules:

- no WAV container in live mode
- no base64 in live mode
- reconnect automatically on socket drop
- continue capture/send while connected

### MKE-K01 (`Mascobot/firmware/main-face-speaker`)

Add live relay mode while preserving existing display/audio code:

- Wi-Fi connect and reconnect logic
- persistent WebSocket client to backend main endpoint
- binary chunk receive loop
- direct PCM -> `i2s_write()` playback
- compute mouth amplitude from chunk samples
- close mouth and output silence when stream disconnects

Behavior rules:

- live mode bypasses WAV HTTP playback path
- mouthLevel updates per received chunk
- if no audio arrives for a timeout window, mouth returns to closed

## Backend Changes

### New responsibilities

Add a live relay layer in `Mascoteach-AI-Service`:

- maintain session registry keyed by `sessionId`
- attach one eye socket and one main socket per session
- relay binary audio frames from eye -> main
- send control events:
  - `peer_ready`
  - `peer_disconnected`
  - `heartbeat`
- basic cleanup on disconnect/timeouts

### Non-goals for this stage

- no AI integration
- no audio persistence
- no audio file serving
- no resampling/transcoding in backend
- no multi-peer conferencing

## Session Model

Each live test uses one `sessionId`, for example:

```text
live-test-01
```

Both devices must join the same session:

- eye device: `eye-01`
- main device: `main-01`

Backend only relays when both peers are connected.

## Error Handling

### ESP32-S3-EYE

- if Wi-Fi drops, reconnect
- if WebSocket drops, reconnect
- if main peer is absent, backend may still accept/control-connect, but binary relay is skipped until peer is ready

### MKE-K01

- if socket disconnects, stop playback and close mouth
- if malformed/non-binary payload is received, ignore it
- if chunks stall, treat as silence

### Backend

- if eye sends audio before main is connected, drop or ignore chunks rather than buffering large history
- keep relay stateless/lightweight
- clean dead sockets on close/error

## Testing Plan

### Stage 1

Connection test only:

- eye connects to backend
- main connects to backend
- backend reports both peers ready

### Stage 2

Audio relay:

- speak into EYE
- hear near-immediate audio from MKE-K01

### Stage 3

Lip-sync:

- verify mouth movement tracks live loudness

## Success Criteria

This stage is successful when:

1. both ESPs connect to the backend simultaneously
2. speaking into EYE produces near-immediate sound from MKE-K01
3. MKE-K01 mouth animation follows chunk amplitude in real time
4. no clip recording/upload wait cycle remains in live mode
5. no AI/TTS/file generation is required for the path to work

## Risks and Mitigations

### Risk: Wi-Fi jitter / clicks

Mitigation:

- start with direct chunk playback
- add tiny jitter buffer on MKE-K01 only if needed

### Risk: format mismatch

Mitigation:

- use fixed PCM16 mono 16 kHz end-to-end
- do not introduce WAV or backend transcoding

### Risk: ESP memory pressure

Mitigation:

- fixed-size small chunk buffers only
- no giant base64 strings in live mode

## Out of Scope

- OpenAI Realtime
- speech recognition
- TTS
- audio persistence
- production auth/security hardening
- internet/cloud deployment beyond local LAN test

