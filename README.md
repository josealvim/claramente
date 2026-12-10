# claramente

A small C daemon that monitors internet connectivity by pinging a target IPv4 address once per minute and logging the result to an append-only plain text file. Designed to track ISP reliability over time.

## Quick Start

```bash
# Build
chmod +x build.sh install.sh
./build.sh

# Install (copies binary to ~/.local/bin and sets up systemd user service)
./install.sh

# Start via systemd
systemctl --user enable --now claramente

# Check status
systemctl --user status claramente

# View log
tail -f ~/.claramente/log.txt
```

## Running Without systemd

```bash
./build.sh
./install.sh
~/.local/bin/claramente
```

Or run directly from the source tree:

```bash
./build.sh
./claramente
```

## Options

| Flag | Description | Default |
|---|---|---|
| `--log PATH` | Log file path | `~/.claramente/log.txt` |
| `--target IP` | Ping target IPv4 address | `1.1.1.1` |
| `--timeout SECS` | Ping timeout in seconds | `5` |
| `--help` | Show help | — |

Examples:

```bash
# Use Google DNS instead of Cloudflare
~/.local/bin/claramente --target 8.8.8.8

# Custom log location
~/.local/bin/claramente --log /var/log/claramente.txt

# All options
~/.local/bin/claramente --target 8.8.8.8 --timeout 10 --log ~/monitor.log
```

## Log Format

Each line is appended in this format:

```
2026-07-14T17:48-03:00 up 12.35ms
2026-07-14T17:49-03:00 down
```

- **Timestamp**: ISO 8601 with minute precision and timezone offset
- **Status**: `up` (ping replied) or `down` (no reply within timeout)
- **RTT**: Round-trip time in milliseconds (only for `up` entries)

## Analyzing the Log

```bash
# Last 20 entries
tail -20 ~/.claramente/log.txt

# Count down minutes today
grep "$(date +%Y-%m-%d)" ~/.claramente/log.txt | grep -c "down" || true

# Uptime for today
grep "$(date +%Y-%m-%d)" ~/.claramente/log.txt | grep -c "up" || true

# Average RTT for today
grep "$(date +%Y-%m-%d)" ~/.claramente/log.txt | grep "up" | \
    sed 's/.*up \([0-9.]*\)ms/\1/' | awk '{s+=$1; n++} END {print s/n " ms"}'
```

## How It Works

1. The daemon starts and pings the target IP once per minute
2. After each ping, it appends a log line (timestamp + status + RTT)
3. It sleeps until the next clock minute, then repeats
4. On `SIGTERM` or `SIGINT`, it shuts down gracefully

The ping is performed via `fork()`/`exec()` of the system `ping` command — no raw sockets, no root privileges required.

## License

Copyright (C) 2026 José Goudet Alvim

This program is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, version 3 of the License.

This program is distributed in the hope that it will be useful, but WITHOUT ANY
WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A
PARTICULAR PURPOSE. See the [LICENSE](LICENSE) file for details.