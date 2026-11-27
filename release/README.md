# SoulMod Distribution Guide

This distribution contains the Windows launcher, the `SoulMod.Runtime.dll` runtime module, JSON package schemas, notices, source-build bootstrap tooling, and user documentation.

## Safety Boundary

SoulMod uses an execution copy. Select an installed game directory only as read-only source input; do not place this distribution in the game directory. The launcher creates and owns a separate managed execution copy, and removal cleans that managed copy rather than changing the installed game.

Game executables, `data.win`, patched `data.win`, saves, screenshots, packages, scratch trees, build artifacts, secrets, and evidence caches are not included in this distribution. Do not add them to the extracted package.

The launcher currently fails closed with `RuntimeDeploymentUnavailable` because this distribution does not provide a safe managed-copy Aurie deployment adapter. It must not patch an installed game or use the legacy injector.

## Package Contents

- `launcher/`: the .NET 8 Windows launcher and its required managed assemblies.
- `runtime/`: the promoted `SoulMod.Runtime.dll` module.
- `schemas/`: v1 `.soulmod` manifest and operation schemas.
- `notices/`: project, Aurie, and YYToolkit notice material.
- `bootstrap/`: the Windows source-build bootstrap script, for developers with separately obtained prerequisites.
- `docs/`: this guide and the project/mod-format/API documentation.

`bundle.manifest.json` records canonical payload paths, byte sizes, and SHA-256 hashes. Keep the ZIP and its `.sha256` companion together. Validate into an empty directory before use:

```powershell
powershell -NoProfile -File tools\validate_release.ps1 -BundlePath .\SoulMod-0.1.0.zip -InstallDirectory .\verified-empty
```
