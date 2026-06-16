# Generated `.pb.h` headers

`protoc`-generated C++ headers for the `.proto` files under `../proto/`.
Matching `.pb.cc` sources live in the conformance test module's
`Private/Generated/`. See `../README.md` for the `protoc` invocation.

These files are kept as pure `protoc` output — no hand-edits. The UE-side
macro pollution that collides with them (`verify` / `check` macros and a
few MSVC warnings emitted by protoc'd code) is handled in the test
module's `Private/CelExprProtos.h` umbrella header, which is what
consumers should `#include` instead of the raw `cel/expr/*.pb.h`.

## Why these are checked in despite the `NO CHECKED-IN PROTOBUF GENCODE` banner

Each file carries protobuf's standard `NO CHECKED-IN PROTOBUF GENCODE`
banner — a blanket warning that gencode is version-locked to the
`protoc` that produced it and can drift from the runtime if the two get
out of step. We vendor it anyway because:

1. **Build determinism.** Developers and CI don't need `protoc` on the
   host to build the conformance tests. Re-running `protoc` is a
   re-vendor step, not a build step.
2. **The version lock the banner warns about is enforced at compile
   time.** Each header includes `google/protobuf/runtime_version.h` and
   asserts `#if PROTOBUF_VERSION != 6030000` (the version that produced
   these files). If the Protobuf module ever moves to a runtime that
   doesn't match, the build fails immediately — there is no silent
   runtime drift window. Drift is loud, not hidden.
3. **Scope is narrow.** These headers are consumed only by the
   conformance test module (a developer-only target), not by shipping
   code.

If the Protobuf module is upgraded, regenerate per `../README.md` step 5
of the re-vendor procedure and re-shelve.
