# Docker demo

Runs the one-machine demo (`scripts/demo.sh`) in a container: build tools,
libraries and Go are in the image, the project is built at image build time,
and the container generates camera clips, formats a storage image and starts
all processes and the dashboard.

```bash
docker build -f deploy/docker/Dockerfile -t vsts-demo .
docker run -d --name vsts --privileged --init -p 127.0.0.1:5001:5001 vsts-demo
docker logs -f vsts            # "Container running" after about 2 minutes
```

Open http://127.0.0.1:5001/. Then, inside the container:

```bash
docker exec -it vsts ./scripts/demo_export.sh      # after 3 minutes of recording
docker exec -it vsts ./build/drm_ctl ps            # resource-manager view
docker exec -it vsts ./scripts/test_integration.sh # needs the demo stopped first
docker stop vsts                                   # stops the demo cleanly
```

Options (`-e NAME=value`): `DEMO_CAMERAS` (2–20, default 4),
`DEMO_STORAGE_GB` (default 4), `DEMO_CLIP_SECONDS` (default 3600; 600 starts
faster). The storage image, logs and exports are in the volume
`/home/vsts/vsts/demo-data`.

## Why `--privileged`

- `vcan0`, the virtual CAN bus, is created inside the container's network
  namespace; that needs `CAP_NET_ADMIN`. The `vcan` kernel module must be
  available on the host (`modprobe vcan`, or it is loaded automatically).
- The resource manager writes to the container's cgroup tree, which Docker
  mounts read-only unless the container is privileged.

cgroups v2 does not allow enabling controllers in a cgroup that has processes
of its own, and in a container every process starts in the root cgroup. The
entry point (`entrypoint.sh`) therefore moves all processes into a leaf group
(`/sys/fs/cgroup/init`) and enables the `cpu` and `memory` controllers before
the demo starts. Without that step `drm_manager` logs
`Device or resource busy` and cannot limit anything.

The resource manager can freeze processes, but only those in the container.

## Measured

Image build: 4 minutes for packages and Go, 100 s for the project. Container
start to running dashboard: 102 s with 4 cameras and 10-minute clips, most of
it generating clips (4 CPUs, 8 GB).
