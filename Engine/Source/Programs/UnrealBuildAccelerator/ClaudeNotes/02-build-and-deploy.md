# Building and deploying the detours

How to build targets and run the deploy scripts is in
[`../README.md`](../README.md). This note covers the traps.

## The stub blob is built separately

The most common reason a fix "isn't firing" is a stale
`UbaStaticStub.bin`. UBT does not build it, so to test locally, run
`DetoursStatic/Build.sh` yourself (Linux or WSL). Statically linked and stripped binaries (Go
tools, patched clang, …) run the stub, not `libUbaDetours.so`, so a fresh
`.so` next to a stale blob runs old code in those binaries with no
warning.

- Anything `Build.sh` compiles or includes needs a `Build.sh` run, on top
  of the UBT target that also uses it. Read `Build.sh` for the list.
- The stub has its own compiler flags. Code that behaves one way in
  `libUbaDetours.so` can behave differently in the stub.
- The UBA binary build rebuilds the `.bin` and delivers it with the other
  UBA Linux binaries. Do not submit it with a source change. Until the
  next delivery it would run against the old host binaries.
- Only the host needs the new blob; remote agents get it from the host.

A change to a versioned format (AGENTS.md hard rule 10) needs both sides
of the wire rebuilt: stub, `UbaDetours`, host and agent.

## Checking that a change landed

Add a unique string (a log message, say `MY-PROBE`) and look for it in
the files the build actually loads:

```bash
strings <bin-dir>/libUbaDetours.so | grep MY-PROBE
strings <bin-dir>/UbaStaticStub.bin | grep MY-PROBE
```

If only `libUbaDetours.so` has it, the blob is stale. Also check that
the binaries are the ones you built: a sync or deploy script can replace
them with farm builds.

## Symptoms of a missed step

| Symptom | Likely cause |
|---|---|
| New behaviour in dynamically linked tools (sh, python, rsync) but not in Go or other static tools | Stub blob stale; rerun `Build.sh` |
| `mmap … = -1 ENODEV` after touching `UbaStaticStub.S` | Bridge clobbered R8/R9, see [03-detour-invariants.md](03-detour-invariants.md) §4 |
| Exit 9666 on random tools, cores in `libUbaDetours.so` PLT entries | `-Wl,-z,now` lost from the link, see [03-detour-invariants.md](03-detour-invariants.md) §2 |
| Directory table assertions, shared-memory or message framing errors | A format changed without rebuilding both sides of the wire |
