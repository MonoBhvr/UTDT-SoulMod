# DTKR Chapter 1 Patch Provenance

The authoritative patch input is user-supplied and remains external to this repository:
`D:\Downloads\manualpatchwindows2.1.3\xdelta\ch1.xdelta`.

- Supplied patch SHA-256: `2317b7d0dd900a2b9b2810f0a800fb253c27bb470891f43d8ab04fed2a606d14`
- Supplied patch size/header: 1,949,116 bytes; `D6 C3 C4 00`
- Repository patch is a different legacy input: SHA-256 `7670146a867aee1dba21495d882284ee524adcfbc79c194148698f32a824d086`, 3,023,603 bytes, header `D6 C3 C4 9F`.
- Verified clean base: Steam `chapter1_windows/data.win`, SHA-256 `82c2bb61b8d78cd287120f6301588fecba34ec5a890bac711b7a8774c760ec70`.
- Decoder: repository `tools/xdelta3-3.0.11-x86_64.exe`; `-d -s` exited 0 in a disposable temp root. The transient output was 17,632,754 bytes, SHA-256 `61fc7ac8cbd729117776c3b412b49ba4de06dbdc76b82f879da55d0c5baa065b`, then deleted.

This decode result does not qualify the existing Chapter 1 operations as a semantic conversion of the supplied patch. STRG semantic identity remains blocked; no decoded `data.win` or patched game data is retained.
