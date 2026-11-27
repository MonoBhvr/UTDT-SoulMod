# Windows-Native CI Runner Runbook

`windows-native` is an optional evidence-producing lane in
`.github/workflows/contract-and-windows.yml`. The managed `managed-contract`
lane remains the required pull-request check. A skipped `windows-native` job is
neutral: it means no approved capacity was advertised, not that a native build
passed or failed.

## Provision a Runner

1. Register a dedicated, non-production Windows x64 self-hosted runner with
   the labels `self-hosted`, `windows`, `x64`, and `soulmod-native`.
2. Install the runner service under a least-privileged account with enough
   local disk space for a disposable checkout, UMT dependencies, Aurie, and a
   disposable game fixture. Do not provision a Steam installation as the
   fixture source.
3. Install Visual Studio 2022 Build Tools with MSVC v143 and CMake, PowerShell
   7, Python 3.12, and the .NET 8 and .NET 10 SDKs. The workflow initializes
   the Visual Studio Developer PowerShell before invoking
   `tools/build_windows.ps1`.
4. Configure the repository actions secrets as absolute directories accessible
   only to the runner service account:
   `SOULMOD_UMT_DEPENDENCY_SOURCE`, `SOULMOD_AURIE_SOURCE`, and
   `SOULMOD_GAME_FIXTURE_SOURCE`. The last directory must contain a clean
   `chapter1_windows/data.win` fixture. Set
   `SOULMOD_GAME_FIXTURES_PROVISIONED` to `true` only after validating that
   clean fixture.
5. Set the repository configuration variable
   `SOULMOD_WINDOWS_NATIVE_AVAILABLE` to `true` only while a healthy runner
   with all required inputs is online. Set it to any other value before
   maintenance or when capacity is absent; native jobs will be skipped before
   runner assignment.

## Dispatch and Evidence

- Manual dispatch runs the lane whenever availability is `true`.
- A pull request runs it only when availability is `true` and the PR has the
  `windows-native` label. Repository maintainers must not apply this label to
  an untrusted fork because the lane consumes repository secrets. Removing the
  label or disabling availability produces a neutral skip and never blocks the
  managed lane.
- The workflow stages external inputs into the checkout, invokes the stable
  `tools/build_windows.ps1` entrypoint, removes staged UMT, Aurie, and game
  material, then uploads stdout, stderr, the exit-code result report, and a
  SHA-256 integrity manifest. Missing or empty evidence fails an executed
  native job.

## Runner Maintenance

1. Set `SOULMOD_WINDOWS_NATIVE_AVAILABLE` away from `true` before stopping or
   updating the runner.
2. Confirm no active `windows-native` job is using the runner, then update its
   toolchain or external dependency directories.
3. Restore availability only after a manual dispatch uploads a complete
   `soulmod-windows-native-evidence` artifact. Inspect the result report and
   integrity manifest rather than relying on log success text.
