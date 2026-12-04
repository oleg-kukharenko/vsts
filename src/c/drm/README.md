# src/c/drm — resource manager

`drm_manager` keeps a table of processes with priorities and enforces them
with cgroups v2 under `/sys/fs/cgroup/telemetry.slice/`. `drm_ctl` is the
command-line client.

| File | What |
|---|---|
| `drm_manager.c` | main loop, priority profiles, register, apply, CPU-load throttling |
| `drm_cgroup.c` | cgroup files: scopes, `cpu.max`, `cpu.weight`, `memory.high`, freeze |
| `drm_ipc_server.c`, `drm_protocol.h`, `drm_client.h` | `/tmp/drm.sock` protocol, server, header-only client |
| `drm_ctl.c` | `status`, `ps`, `set-priority`, `force-context`, `incident`, … |

Build: `ninja -C build drm_manager drm_ctl`; then
`sudo setcap cap_dac_override,cap_kill+ep build/drm_manager`, or run under a
systemd unit with `Delegate=cpu memory pids`.

Check, while the demo runs: `./build/drm_ctl ps`;
`./build/drm_ctl set-priority depth_emu frozen` and back to `low`.

Run it in a VM or a container: it can freeze processes.
Details: [docs/resource-manager.md](../../../docs/resource-manager.md).
