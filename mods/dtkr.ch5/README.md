# DTKR Chapter 5 Conversion Status

Status: decoded input recovered, but semantic package conversion remains BLOCKED and fail-closed. This directory is not a completed `.soulmod` source package.

## Input Inventory

- Authoritative patch source: user-supplied external input `D:\Downloads\manualpatchwindows2.1.3\xdelta\ch5.xdelta`.
- Authoritative patch SHA-256/size/header: `d9ec327fd6617832b8190297182ec20fb952f43433c38036414882464c64449e`; 17,444,559 bytes; `D6 C3 C4 00`.
- Repository `mods/dtkr.ch5/patch.xdelta` is a different legacy input: `650e319ea21c8b1a4d3539e1537b6dee53b7902d4481c138ccc02b4aa1e35f68`; 13,210,992 bytes; `D6 C3 C4 32`.
- Verified clean Steam base: `chapter5_windows/data.win`, SHA-256 `370dfd141d2955d5a1960122919b16e4092b52ffbb85fda541bc4680c6b3b85c`.

## Blocker

Repository `tools/xdelta3-3.0.11-x86_64.exe -d -s` decoded the authoritative input against that exact base with exit 0. The transient output was 188,165,500 bytes, SHA-256 `9dc03a5104ca4b68903fdc4678553020f06cd7fd90275b6f058cf0fb6d87132c`, and was deleted with its disposable root. No patched `data.win` is retained. STRG has no stable semantic identity, so no operations, assets, or target fingerprint were generated; the manifest intentionally remains without `targets` or `targetDataSha256` rather than accepting an empty placeholder.

Resume only with an approved stable STRG identity and authentic semantic conversion path. Do not commit decoded or patched game data.
