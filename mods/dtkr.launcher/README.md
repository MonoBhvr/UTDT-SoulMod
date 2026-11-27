# DTKR Launcher Patch Conversion Status

Status: decoded input recovered, but semantic package conversion remains BLOCKED and fail-closed. This directory is not a completed `.soulmod` source package.

## Input Inventory

- Authoritative patch source: user-supplied external input `D:\Downloads\manualpatchwindows2.1.3\xdelta\launcher.xdelta`.
- Authoritative patch SHA-256/size/header: `fcee6ba51bcc5938bbeb94a4b42692098283703852e1d1cc60a28fcf47ad6df2`; 818,905 bytes; `D6 C3 C4 00`.
- Repository `mods/dtkr.launcher/patch.xdelta` is a different legacy input: `8424ac4a0405e53088392d55da04cdbe1df852c0111377bcd6d2efc7f1e6ce89`; 2,260,611 bytes; `D6 C3 C4 86`.
- Verified clean Steam launcher base: `data.win`, SHA-256 `82a7041a530407c5f17e439a97bdf53e4a24e30775a7ecbc2879369b9d2441d6`.

## Semantic Blocker

Repository `tools/xdelta3-3.0.11-x86_64.exe -d -s` decoded the authoritative input against that exact base with exit 0. The transient output was 4,250,162 bytes, SHA-256 `aa21320463b77ef60db31d6d07bc8117a05e7031e81e23b38e894bb9cfa4a766`, and was deleted with its disposable root. No patched `data.win` is retained.

STRG has no stable semantic identity, so no operations, assets, or target fingerprint were generated. `operations.json` remains empty and the manifest intentionally remains without v1 `targets` or `targetDataSha256`; it must not be treated as a completed package.

Resume only with an approved stable STRG identity and authentic semantic conversion path. Do not commit decoded or patched game data.
