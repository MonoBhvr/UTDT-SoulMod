# DTKR Chapter 3 Conversion Status

Status: decoded input recovered, but semantic package conversion remains BLOCKED and fail-closed. This directory is not a completed `.soulmod` source package.

## Input Inventory

- Authoritative patch source: user-supplied external input `D:\Downloads\manualpatchwindows2.1.3\xdelta\ch3.xdelta`.
- Authoritative patch SHA-256/size/header: `f0d3df63d0bf00cf62a9695c80fcea7d41b955c6ed0350d842f9a9bb8c155d2d`; 13,436,709 bytes; `D6 C3 C4 00`.
- Repository `mods/dtkr.ch3/patch.xdelta` is a different legacy input: `01e213df1dc9a7ff560fecc79ce9f2632b6b4a902e55c9de1bda50fce096e4a1`; 9,195,077 bytes; `D6 C3 C4 73`.
- Verified clean Steam base: `chapter3_windows/data.win`, SHA-256 `c1a0925343694ec9b9adcbf2f916a720b02fd1b999286cfe8fe6a52f3320f714`.

## Blocker

Repository `tools/xdelta3-3.0.11-x86_64.exe -d -s` decoded the authoritative input against that exact base with exit 0. The transient output was 143,128,794 bytes, SHA-256 `7c4a54a14399b2216872ed8bb0c37c620c2f2782f76347d5258b1bfcdccd5ca6`, and was deleted with its disposable root. No patched `data.win` is retained. STRG has no stable semantic identity, so no operations, assets, or target fingerprint were generated; the manifest intentionally remains without `targets` or `targetDataSha256` rather than accepting an empty placeholder.

Resume only with an approved stable STRG identity and authentic semantic conversion path. Do not commit decoded or patched game data.
