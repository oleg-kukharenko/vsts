# Security

## Reporting a vulnerability

Send a description by email to the address in [SUPPORT.md](SUPPORT.md), with
"VSTS security" in the subject.
Include the version or commit, the steps to reproduce and the impact you
expect. You will get an answer within a week. Please do not publish the
details before a fix or an agreed date.

## Scope and known limitations

VSTS is an MVP that has run only on a bench. Points to know before exposing
any part of it to a network:

- **MQTT** between the recorder and the broker has no TLS and no
  authentication. The example configuration binds Mosquitto to 127.0.0.1 and
  carries recorder traffic through an SSH tunnel. Do not bind ports 1884 or
  9001 to a public address.
- **The dashboard server** has an optional access code (`VSTS_GATE_CODE`).
  Without it, anyone who can reach the server can read live telemetry,
  download exports and start or stop the recorder. Bind it to 127.0.0.1 and
  put nginx with HTTPS in front of it for any other use.
- **Formatting the storage** from the dashboard is disabled unless
  `FORMAT_PASSWORD` is set, and is allowed only from owner addresses
  (`OWNER_IP`, loopback).
- **The daemon's IPC socket** (`/tmp/telemetry_daemon.sock`, mode 0600) has
  no authentication; any process of the recorder user can format the storage
  or stop the daemon through it.
- **SSH from the dashboard server to the recorder** checks the host key only
  when `STAND_KNOWN_HOSTS` is set.
- **The resource manager** needs `cap_dac_override` and `cap_kill`, or a
  delegated cgroup subtree. With `cap_dac_override` it can write any file;
  prefer systemd delegation (`Delegate=` in the service unit).
- **The mobile app** gets the access code at build time
  (`--dart-define=VSTS_ACCESS_CODE=...`), so it is contained in the APK. Do
  not distribute such a build outside the people who may see the dashboard.

There are no supported releases; fixes go to the `main` branch.
