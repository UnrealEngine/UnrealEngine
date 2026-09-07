# Terminal launch helper

The terminal helper requests interactive terminal assistance without choosing an
operating system. Its first implementation supplies a Windows terminal for an
installed native command. Select **Run in terminal** for an existing package, or
opt a launch profile into the helper:

```json
{
  "runCommand": {
    "fileName": "example.exe",
    "launchHelper": "terminal"
  }
}
```

`launchHelper` selects an optional launch participant, not a GUI/CLI category.
Only `terminal` is currently supported. Other preparation, environment, input,
or wrapper helpers are future concepts, not supported configuration. Unknown
helpers fail validation. Omission preserves existing launch behavior.

The field is valid only on a runCommand leaf, including a named profile. It is
not valid on profile containers, install/update/uninstall commands, or popup
commands. Existing workspace-generated profiles retain it. Changing a declared
helper requires reselection of a tool-defined profile. Unannotated profile hashes
and context-based workspace selections remain compatible.

## Platform contract and implementation boundary

**Decision: a platform-neutral helper identifier with platform-specific backends.**
`launchHelper: "terminal"` expresses the requested assistance, not Win32 console
creation or a PowerShell dependency. Future macOS and Linux backends should use
this same helper value, not add `windowsTerminal`, `macTerminal`, or `linuxTerminal`
manifest values. Packages still need platform-appropriate executables and arguments.
A shared helper name does not make every tool command portable.

| Platform | Current status and intended boundary |
| --- | --- |
| Windows | Implemented backend. Win32 console lifecycle, .exe/.com eligibility, system PowerShell prompt, Windows resolution sources, and Windows runtime payload are its mechanisms. |
| macOS | The application target exists, but this helper is unavailable. A backend needs a proven terminal-session bootstrap, executable rules, shell/signal behavior, and macOS helper packaging. |
| Linux | Not currently an application target. If Linux support is added, define supported desktop terminal hosts, executable permissions, shell/signal behavior, and explicit no-terminal/headless failure behavior. |

Keep profile identity, deployment guards, cwd precedence, fixed-plus-saved argument
ordering, cancellation before launch, and handoff-versus-child-success semantics
shared. A backend must preserve argument data, an independent interactive session,
visible child outcomes, and a usable prompt. Native executable eligibility,
terminal discovery/bootstrap, argument encoding and OS limits, signal/job control,
prompt executable, and helper packaging belong to the platform implementation.

The current code is not yet a pluggable backend system. Before enabling a second
platform, consolidate the existing Windows assumptions behind a small terminal
capability/launch boundary that the UI can query:

- `TerminalLaunchCommand.Validate` and `IsNativeExecutable` currently enforce
  Windows executable suffixes despite being compiled into shared consumers.
- `ToolCatalog.CreateTerminalLaunch` chooses the Windows helper executable and
  performs the current OS guard. Keep the surrounding catalog policy shared.
- `TerminalRunner` owns Win32 console APIs and the PowerShell prompt.
- `TerminalLaunchViewModel.SupportsTerminal` and `ShowRunInTerminal` currently
  contain eligibility/availability assumptions. Future UI should consume backend
  capabilities rather than accumulate additional OS-specific checks.
- `ToolboxCli.targets` and the native integration fixtures currently qualify only
  the Windows implementation.

Retain the existing process-runner seam. Do not add empty backend stubs, a helper
registry, new producer modes, or guessed terminal invocation rules now. In
particular, a macOS terminal bootstrap may involve command-text APIs. That does
not permit joining user argv into shell code. Design and test the data handoff
explicitly instead of assuming the Windows transport works unchanged.

Before advertising a new backend, run its native argv/cwd, interactive I/O,
interrupt, parent-exit, failure, and packaged-helper checks. Keep schema/settings
compatibility tests shared, with platform-native process fixtures for integration.
A valid helper declaration does not imply local availability. Unsupported or
unavailable execution must remain explicit, never silently become a direct launch.
Forms, discovery, and other helper concepts remain separate deferred work.
## User behavior

The terminal dialog uses the saved launch profile if it still resolves. Otherwise
choose a current profile explicitly. Profile selection in this dialog is for this
launch only. After an accepted handoff, Toolbox remembers an editable folder
separately for that tool and launch profile in its per-user launch settings.
Cancellation and rejected handoffs do not change the remembered folder.

Direct and tray launches of terminal-annotated profiles also use the remembered
folder when the manifest does not fix one. An unavailable remembered folder
rejects the launch rather than falling back to the user profile. Successful tray
launches remain one click. Rejected tray launches show a dismissible error window.

A nonempty manifest workingDirectory wins and is displayed read-only. Relative
manifest directories still resolve beneath the installed deployment. Otherwise
the dialog restores the remembered folder, or initially uses the user profile
when none has been saved. Missing or invalid remembered folders remain visible
for correction and cannot launch. Folder selection does not require workspace
discovery. A preference-save failure is reported separately from an already
accepted terminal handoff and does not retry the launch.

Fixed arguments are followed by saved Additional Arguments, one entry per
argument. The existing editor's @json: encoding preserves empty and multiline
values. Toolbox never turns these entries into shell command text. Exact-argv
handling ends at the native executable boundary.

The first helper supports native Windows .exe/.com targets, not batch/script
entry points. Existing direct launchers such as ushell.bat remain unassisted and
unchanged. Do not annotate ushell's current batch entry with this helper simply
because it is a CLI. No ushell dependency is introduced for other tools.

## Current Windows handoff and lifetime

Toolbox resolves the executable once through its existing resolver, including
persisted Windows PATH and machine App Paths after deployment/cwd/PATH precedence.
An MSI changing PATH does not itself require a producer-owned launcher. Toolbox
requires an existing fully qualified result for terminal handoff. This lookup
does not refresh the entire environment inherited by the child process.

The bundled CLI receives the executable, cwd, and child argv through ArgumentList.
It opens a separate console, starts the native child through ArgumentList, shows
its exit status, and retains the fixed system Windows PowerShell prompt. Ctrl+C
reaches the child without terminating the helper. Toolbox exit does not own or
terminate the terminal. No interactive streams are captured by Toolbox.

An accepted handoff means the helper process started, not that the child started
or succeeded. Toolbox shows preflight/helper-start failures. The helper reports
child-start failures. A missing cwd never causes a command retry elsewhere. Only
the prompt may use a visibly explained fallback directory.

There are no request files, startup expiry, cleanup jobs, or child-start
acknowledgements. Arguments have ordinary OS process visibility and are not a
secret transport. Do not log their contents.

## Delivery and compatibility

The published Windows cli subtree includes its self-contained runtime and matches
the selected Windows RID. Users do not need an SDK, global .NET runtime, Windows
Terminal, or PowerShell 7. macOS retains its application path but terminal-helper
launch reports unsupported. This is not Linux application support.

Ship Toolbox support before annotated producer manifests. Older strict clients
reject launchHelper. A mixed-client feed needs a verified minimum-version or
capability gate. Do not assume a manifest-version label supplies that gate.

Release qualification still requires the installed and self-updated payload on
a clean Windows machine, actual ushell compatibility, and an end-to-end tool UI
journey. Source/unit checks do not substitute for those checks.

## Automated console integration tests

The sibling test project owns the native console cases in xUnit under
`Category=TerminalIntegration`. They are non-parallel and opt-in because they
open real Windows consoles. Without `UNREAL_TOOLBOX_TERMINAL_HELPER`, they report
an explicit skip. Once opted in, missing helper, recorder, or parent fixtures
fail the tests instead of skipping. Non-Windows hosts report an explicit skip.

The test project builds and copies a small managed parent executable. That
fixture and the native recorder/controller own all console attachment and
interruption. The xUnit host never attaches to or detaches from a console.
Assertions, bounded waits, process cleanup, and evidence diagnostics live in C#.
Native records are published atomically. Evidence is retained in per-test folders
and their paths are included in xUnit output.

Set the following test-host environment variables when running the category:

| Variable | Purpose |
| --- | --- |
| `UNREAL_TOOLBOX_TERMINAL_HELPER` | Absolute path to the helper executable. Supplying this opts in. |
| `UNREAL_TOOLBOX_TERMINAL_RECORDER` | Absolute path to the compiled native test recorder/controller. Required after opting in. |
| `UNREAL_TOOLBOX_TERMINAL_ISOLATE_RUNTIME` | Set to `1` to require a self-contained helper and redirect its global runtime roots to a missing test directory. |
| `UNREAL_TOOLBOX_TERMINAL_EVIDENCE` | Optional absolute evidence root. Defaults to a temporary directory. |

Run directly through `dotnet test` without PowerShell as the driver. In this
example, TestProject, Helper, and Recorder hold the corresponding absolute paths:

```powershell
dotnet test "$TestProject" -c Development --filter 'Category=TerminalIntegration' `
    --environment "UNREAL_TOOLBOX_TERMINAL_HELPER=$Helper" `
    --environment "UNREAL_TOOLBOX_TERMINAL_RECORDER=$Recorder" `
    --environment 'UNREAL_TOOLBOX_TERMINAL_ISOLATE_RUNTIME=1' `
    -- RunConfiguration.TreatNoTestsAsError=true
```

`RunTerminalLaunchSmokeTest.ps1` is an optional convenience wrapper. It accepts
Helper and an optional precompiled Recorder. If Recorder is omitted, run from a
Visual Studio developer shell so it can compile the native C++ fixture. It then
invokes the xUnit category with test-host environment settings and propagates the
test exit code. It does not contain a second assertion or console-control runner.
The wrapper requires PowerShell 7, but direct xUnit execution and end users do not.

The suite checks desktop/attached parent exit, abrupt parent termination, literal
native argv/cwd, Ctrl+C, actual prompt input, a second native CLI, disappeared
inputs, malformed helper arguments, and simultaneous commands with isolated
interrupts. It also verifies cleanup if the parent control pipe is abandoned
before the explicit ownership handoff. Installed/self-update, actual ushell, and
full-app user journeys remain
separate release qualification checks.
