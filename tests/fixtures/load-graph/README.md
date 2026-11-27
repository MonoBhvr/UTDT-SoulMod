# Load graph malformed fixtures

These packages exercise the runtime load-graph boundary. `missing-version` and
`invalid-priority` fail manifest parsing. The remaining packages parse but fail
typed dependency-graph validation when combined with the package named by their
edge. `duplicate-id-a` and `duplicate-id-b` form the duplicate-ID case.
