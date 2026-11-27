# ADR-0003: Network Transport Split (Unreliable State Channel + Reliable Control Channel)

- **Status:** Proposed (Awaiting Approval)
- **Date:** 2026-11-27
- **Scope:** `src/network/NativeSocket.h`, `src/network/NativeSocket.cpp`, `src/network/NetworkProtocol.h`, `src/network/NetworkManager.cpp`, `src/network/AuthoritativeWorld.cpp`, `src/server/server_main.cpp`

## Context

Verified source state on `main`:
- `NativeSocket` opens `AF_INET, SOCK_STREAM, IPPROTO_TCP` non-blocking sockets with `TCP_NODELAY`.
- `StreamFrameParser` and `NetworkProtocol` (protocol version 2) frame messages with magic `0x41524348`, monotonic sequence numbers, and strict bounds.
- `NetworkManager::Impl` guards state under a single `std::mutex` and drives both the 128 Hz server input loop (`AuthoritativeWorld`) and snapshot distribution (`SnapshotInterpolation`, 4-tick / 31.25 ms presentation delay) over the same TCP stream.
- `server_main.cpp` enforces 128 Hz tickrate, `dm_arena` map, and rejects password/RCON flags as unimplemented.

Under packet loss or reordering on non-LAN links, a single TCP stream causes head-of-line (HOL) blocking: lost packets stall newer player input and world-state snapshots even though older state snapshots are superseded within 7.8–15.6 ms.

## Options Considered

1. **Keep TCP-Only Transport:**
   - Pros: Simple framing, already verified by `Archura.Network.ProcessIntegration` and `Archura.Network.Backpressure`.
   - Cons: Unbounded HOL latency spikes under real packet loss; cannot support responsive client-side prediction + reconciliation cleanly over WAN links.
2. **Dual-Channel Transport (UDP Unreliable Sequenced State + Reliable Control) (Recommended):**
   - **Control Channel (TCP or reliable-ordered UDP envelope):** Handshake (`Hello`/`Welcome`), session token binding, disconnect reasons, chat/events, and future auth/RCON.
   - **Gameplay State Channel (UDP `SOCK_DGRAM`):** Sequenced `PlayerInputPacket` (redundant recent inputs for loss tolerance) and delta/full `WorldSnapshot` datagrams, dropping stale/out-of-order packets instead of stalling.
   - **Security & Robustness:** Bind UDP packets to an authenticated `sessionToken` generated via OS CSPRNG (`BCryptGenRandom` on Windows, `getrandom`/`/dev/urandom` on POSIX), enforce per-peer packet-rate and byte budgets, and retain `StreamFrameParser` / packet decoder fuzzing.

## Verification & Measurement Gate Before Implementation

Before writing production UDP transport code:
1. Add fuzz/property tests for `StreamFrameParser` and `NetworkProtocol`.
2. Implement an in-process or loopback packet-loss/jitter harness (0%, 2%, 5% loss; 20–80 ms RTT) comparing current TCP P50/P95/P99 snapshot delivery latency against the proposed UDP channel.
3. Implement client-side local player prediction + reconciliation (`AuthoritativeWorld`) and vertical/player-player collision after approval of this ADR.
