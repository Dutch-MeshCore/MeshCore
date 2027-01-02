# Releasing Firmware

DutchMeshCore firmware is released with the **DMC Firmware Release** button on GitHub: Actions → DMC
Firmware Release → Run workflow. It checks out the right branch itself and creates a draft release,
which you review and publish by hand.

See [Building a release](https://github.com/Dutch-MeshCore/MeshCore/blob/dmc-dev/dmc-docs/releases.en.md#building-a-release-maintainers)
for the firmware sets, channels and options.

Do not push the upstream tags (`companion-v1.0.0`, `repeater-v1.0.0`, `room-server-v1.0.0`): they do not
make a DMC release.
