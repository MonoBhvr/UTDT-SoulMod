# DTKR Chapter 4 Conversion Status

Status: decoded input recovered, but semantic package conversion remains BLOCKED and fail-closed. This directory is not a completed `.soulmod` source package.

## Input Inventory

- Authoritative patch source: user-supplied external input `D:\Downloads\manualpatchwindows2.1.3\xdelta\ch4.xdelta`.
- Authoritative patch SHA-256/size/header: `97c248e2b3c4a9ec912819fe70a4de61d7e35724de5ae7bf56c4e50bd205bf14`; 6,171,501 bytes; `D6 C3 C4 00`.
- Repository `mods/dtkr.ch4/patch.xdelta` is a different legacy input: `ecb4da4409e1a78be69926959947aec9d9c1c3f4309d844327605b45e76a559c`; 67,884,972 bytes; `D6 C3 C4 C5`.
- Verified clean Steam base: `chapter4_windows/data.win`, SHA-256 `ed64789586238b52375e994e1c1cf13694dd2d0dab57d13e639b9c892e37d8f2`.

## Blocker

Repository `tools/xdelta3-3.0.11-x86_64.exe -d -s` decoded the authoritative input against that exact base with exit 0. The transient output was 138,825,600 bytes, SHA-256 `2dd128dde7b7eb8d4b6c2593cda74e958b455906f467abb07e8503cefa39da97`, and was deleted with its disposable root. No patched `data.win` is retained. STRG has no stable semantic identity, so no operations, assets, or target fingerprint were generated; the manifest intentionally remains without `targets` or `targetDataSha256` rather than accepting an empty placeholder.

Resume only with an approved stable STRG identity and authentic semantic conversion path. Do not commit decoded or patched game data.
