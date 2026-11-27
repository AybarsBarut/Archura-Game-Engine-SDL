# Archura Dedicated Server (`ArchuraServer`)

Headless authoritative server binary (`src/server/server_main.cpp`) using `GameLoopHarness` (backlog-preserving fixed step), `AuthoritativeWorld`, and `NativeSocket` non-blocking TCP transport (`StreamFrameParser` protocol v2).

## Building

- **Windows (contracts / full build):**
  ```powershell
  cmake --preset windows-contracts
  cmake --build --preset contracts-release --target ArchuraServer ArchuraNetClient
  ```
- **Linux (headless):**
  ```bash
  cmake --preset linux-headless-release
  cmake --build --preset linux-headless-release --target ArchuraServer ArchuraNetClient
  ```

On startup, `CMakeLists.txt` copies `server_config.json` alongside `ArchuraServer`.

## Running & CLI Options

```powershell
.\ArchuraServer.exe --help
.\ArchuraServer.exe --config server_config.json --port 27015 --maxplayers 16
```

- Only one `--config <file>` argument is permitted; missing or malformed files exit with status `1` before opening a listener socket.
- CLI flags override file settings regardless of argument order; repeated scalar flags follow last-value precedence.
- Integer CLI flags reject leading `+`, whitespace, trailing suffixes, or overflow.
- On successful socket bind, `ArchuraServer` prints `NETWORK_READY <port>`.

## Configuration (`server_config.json`)

Config files are bounded to 1 MiB and parsed strictly as JSON objects (duplicate keys, quoted numbers, numeric booleans, invalid Unicode, or trailing tokens are rejected).

| JSON Field | Default | Constraints / Current Runtime Policy |
| --- | --- | --- |
| `server_name` | `"Archura Server"` | String |
| `port` | `27015` | Valid TCP port |
| `max_players` | `16` | `1..1024` (`NetworkLimits::maxClients`) |
| `tickrate` | `128` | **Must be `128`**; other values exit `1` |
| `snapshot_rate` | `64` | Snapshot broadcast rate (Hz) |
| `map` | `"dm_arena"` | **Must be `"dm_arena"`** (only shared arena currently supported) |
| `game_mode` | `"deathmatch"` | String |
| `password` | `""` | **Must be empty**; non-empty password exits `1` (auth not implemented) |
| `enable_rcon` | `false` | **Must be `false`**; `true` exits `1` (RCON not implemented) |
| `rcon_password` | `""` | Unused while RCON is disabled |
| `connection_timeout` | `10.0` | Finite float in `[0.1, 120.0]` seconds (handshake timeout) |
| `client_timeout` | `30.0` | Finite float in `[connection_timeout, 600.0]` seconds (idle timeout) |
| `verbose_logging` | `false` | Prints per-second tickrate when `true` |
| `log_file` | `"server.log"` | String |

## Limits & Security Notes

- **Authoritative Simulation Scope:** Swept XZ player movement against built-in `dm_arena` obstacles. Vertical physics, player-to-player collision, combat/damage, and client-side prediction/reconciliation are not yet implemented.
- **Transport:** TCP-only (`TCP_NODELAY`) with strict sequence numbers, per-peer send queue caps (`NetworkLimits::maxQueuedBytesPerPeer`), handshake/idle timeouts, and `4096` queued input events cap per tick. Legacy client-position relay is rejected when `authoritativeInputOnly = true`.
- **Threat Boundaries:** Do not expose `ArchuraServer` directly to untrusted public networks without external rate-limiting/firewalling until CSPRNG session tokens, per-peer packet rate limits, and authentication are completed (tracked in WS-1 and [ADR-0003](docs/adr/0003-network-transport-udp-and-control-channel.md)).

For full CLI validation rules and serialization guarantees, see [docs/BUILD_GUIDE.md](docs/BUILD_GUIDE.md#dedicated-server-configuration) and [docs/archive/server-overview.md](docs/archive/server-overview.md).
