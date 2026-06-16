# cel-spec 0.25.2 (vendored)

Source: https://github.com/google/cel-spec
Release tag: v0.25.2
Upstream tarball: https://github.com/google/cel-spec/archive/refs/tags/v0.25.2.tar.gz
License: Apache 2.0 (see LICENSE)

## What's vendored

- `proto/cel/expr/{value,syntax,checked,eval}.proto` — schemas the
  conformance runner needs to parse `cel.expr.Value` bindings.
- `proto/cel/expr/conformance/test/simple.proto` — the `SimpleTest` /
  `SimpleTestFile` schemas the runner deserialises corpus rows into.
- `conformance/*.textproto` — the full upstream corpus from
  `tests/simple/testdata/` (30 suites). Which suites actually run is
  controlled by `ConformanceManifest.json` in the test module, not by
  what's present on disk here.

The `include/` directory holds protoc-generated `.pb.h` files. The matching
`.pb.cc` sources live in the test module's `Private/Generated/`.

## Regenerating `.pb.h` / `.pb.cc`

Generated code is checked in so the build is deterministic and doesn't
require `protoc` on every developer machine. Re-running `protoc` is part
of the re-vendor flow, not the build.

To regenerate (developer action at vendor time, from this directory):

    protoc \
      --proto_path=proto \
      --proto_path=<protobuf-includes>/proto \
      --cpp_out=include \
      proto/cel/expr/value.proto \
      proto/cel/expr/syntax.proto \
      proto/cel/expr/checked.proto \
      proto/cel/expr/eval.proto \
      proto/cel/expr/conformance/test/simple.proto

The matching `.pb.cc` sources go under
`FortniteGame/Plugins/ForEngine/CelExpressionEvaluator/Tests/CelExpressionEvaluatorTests/Private/Generated/`.

## Re-vendor procedure

1. Confirm cel-spec's TPS still covers the new release tag (or file a
   new TPS request).
2. Update the `Version` field in `../CelSpec.Build.cs` and the literal
   in `../Private/CelSpec.cpp`.
3. `p4 move` this directory to the new version folder name so rename
   history survives.
4. Replace `proto/` and `conformance/` files from the new upstream
   release.
5. Re-run `protoc` per the invocation above.
6. Re-check curation: `ConformanceManifest.json` under
   `FortniteGame/Plugins/ForEngine/CelExpressionEvaluator/Tests/CelExpressionEvaluatorTests/TestData/`
   may need `include` / `skip` updates if upstream restructured suites.
7. Run `CelConformanceTest`; address any new failures.
