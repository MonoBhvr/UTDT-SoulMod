# DTKR Chapter 2 Conversion Status

Status: decoded input recovered, but semantic package conversion remains BLOCKED and fail-closed. This directory is not a completed `.soulmod` source package.

## Input Inventory

- Authoritative patch source: user-supplied external input `D:\Downloads\manualpatchwindows2.1.3\xdelta\ch2.xdelta`.
- Authoritative patch SHA-256/size/header: `8c7ca0e5c363d54625bfe5dbbf92f8635b0e897770cec9a1a615f02c48d25d11`; 2,054,547 bytes; `D6 C3 C4 00`.
- Repository `mods/dtkr.ch2/patch.xdelta` is a different legacy input: `c74d593bcab02dc2566fd88474e38f0c12cdba93a691e626dfede34458e8fb37`; 3,734,733 bytes; `D6 C3 C4 7A`.
- Verified clean Steam base: `chapter2_windows/data.win`, SHA-256 `047c5ab003e3e017a709c02757e119c81e0327760169512110fd276b19241e68`.

## Blocker

Repository `tools/xdelta3-3.0.11-x86_64.exe -d -s` decoded the authoritative input against that exact base with exit 0. The transient output was 68,971,254 bytes, SHA-256 `45fe515a1b54b8ca03b998017acbea3fecd52d46199a13ef2ec7bd70c0f70c68`, and was deleted with its disposable root. No patched `data.win` is retained. STRG has no stable semantic identity, so no operations, assets, or target fingerprint were generated; the manifest intentionally remains without `targets` or `targetDataSha256` rather than accepting an empty placeholder.

Resume only with an approved stable STRG identity and authentic semantic conversion path. Do not commit decoded or patched game data.
