# SubmitTool Linux and Mac package smoke test

On Linux and Mac the SubmitTool executable links the Lore library at load time (only Win64 delay-loads it). A package where the library is missing, unsigned or unloadable therefore stops SubmitTool starting for Perforce users too. The Linux and Mac package steps of the SubmitTool packaging graph run `Build/<Platform>/CheckPackage.sh` on the staged package; this page is the manual check around it.

## What the node check does

- Linux: `ldd` must succeed on the staged binary and print no `=> not found`, and `liblore.so` must sit next to the binary.
- Mac: every `@rpath/`, `@executable_path/` and `@loader_path/` dependency in `otool -L` must resolve to a file inside `SubmitTool.app` (`@rpath/` entries are resolved through the binary's `LC_RPATH` entries), and `liblore.dylib` must exist at `Contents/UE/Engine/Binaries/Mac`. On build machines each resolved library must also pass `codesign --verify --strict`.

## Smoke test (run on a package from a preflight or a deploy build)

1. Unzip the package on a Linux x86_64 machine or an Apple-silicon Mac.
2. Perforce workspace: launch with `-server <server> -user <user> -client <client> -root-dir <workspace root> -cl <cl>`. Expect the window to open and the log to say `Source control provider: perforce`. Also run once with `-validate`.
3. Lore workspace: launch with `-root-dir <Lore workspace root>`, then with `-provider lore -validate -revision <rev>`. Expect `Source control provider: lore` and no "this build has no Lore support" message.
4. Negative test: on a copy of the package delete the staged library (`liblore.so` under `Engine/Binaries/Linux`, or `liblore.dylib` under `SubmitTool.app/Contents/UE/Engine/Binaries/Mac`) and run `CheckPackage.sh` by hand from the workspace (`Engine/Programs/SubmitTool/Build/<Platform>/`, it is not in the zip) as the node does. It must exit non-zero and print the unresolved or missing library. Launching the copy on a Perforce workspace is expected to fail at load time, which is the failure the node check guards against.
   - Linux: `bash CheckPackage.sh <package>/Linux <package>/Linux/Engine/Binaries/Linux/SubmitTool liblore.so`
   - Mac: `bash CheckPackage.sh <package>/Mac/SubmitTool.app liblore.dylib 0`

## Inspection commands

- Linux: `readelf -d <binary> | grep -E "NEEDED|RUNPATH|RPATH"`, `ldd <binary>`.
- Mac: `lipo -archs <binary>`, `otool -L <binary>`, `otool -l <binary> | grep -A2 LC_RPATH`, `codesign -dvv <dylib>`.
