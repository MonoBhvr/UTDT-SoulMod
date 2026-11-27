# SoulMod UMT Worker Protocol

`SoulMod.UmtWorker` is the isolated .NET 10 process that is the only converter-side project permitted to reference UndertaleModLib. The .NET 8 converter communicates with it only through request/result JSON and generated staging artifacts.

## Build And Publish

Use `tools/build_windows.ps1` to publish the self-contained `win-x64` worker. It clears and recreates `artifacts/umtdiff/win-x64`, passes `UmtWorkerDependencyDirectory` only to the worker project, and pins the fresh executable into converter tests through `SoulModUmtWorkerPath` and `SOULMOD_UMT_WORKER_PATH`.

The worker is included in `converter/SoulMod.Converter.sln`; solution builds must receive the same `-p:UmtWorkerDependencyDirectory=...` property. This supports compile-time admission without adding an UndertaleModLib reference to any `net8.0` converter project.

## Versioning Rules

`protocolVersion` is a lockstep request/result contract. Increment it for any incompatible JSON shape, semantic interpretation, artifact validation, or parser-identity change. Update the client and worker together, add focused positive and stale-version tests, then publish a fresh worker before converter tests.

Never accept a mismatched protocol or parser version. The client must surface a typed `InvalidDataException`; the importer must emit no package or fallback artifact after that failure. Additive fields that the current client can safely ignore do not require a bump, but any new executable semantic output does.

STRG remains intentionally absent from protocol v4: UndertaleModLib 0.8.4.1 exposes only `UndertaleString.Content`, not a stable persisted identity. Do not introduce ordinal, content-only, offset, object-address, or synthesized identities. Add STRG transport only after an approved stable identity contract exists.
