# UnrealGameSync UI on macOS

This is the browser-based UGS front end also used on Linux. It uses the shared UGS
workspace settings and the `ugs` CLI for syncing and building.

From a synced workspace, run:

```sh
Engine/Source/Programs/UnrealGameSync/UnrealGameSyncUi/install-mac.sh
```

The installer requires the .NET 10 SDK, Xcode command line tools (including Swift),
`python3`, and the Perforce `p4` CLI. It builds
the UI and CLI, installs launchers in `~/.local/bin`, and creates
`~/Applications/UnrealGameSync.app`, and pins it to the Dock. Reinstalling keeps one
shortcut at the same location. It supports Apple Silicon and Intel Macs using
the installed SDK's architecture. Keep the source workspace available: the launchers
run the binaries built there. Rerun the installer after updating the source.

Open **UnrealGameSync.app** in Finder, or run `~/.local/bin/ugs-app`. The launcher
opens a native macOS window using the system WebKit engine. UGS has its own name and
icon in the Dock and Command-Tab switcher; Chrome is no longer required. External
links open in your default browser. The server listens only on `127.0.0.1:6780` and
keeps running after closing or quitting the window, so reopening the app reconnects
to the same session. Command-W closes the window; the Dock shortcut brings it back.
Command-Q quits the native app without stopping an ongoing sync. After reinstalling,
quit and reopen UGS to use the updated native window.

Use **+** in the tab strip to add a `.uproject`. **Browse…** opens a folder browser;
select a project file and press **Add**. Home-relative paths such as
`~/p4/fn/Samples/Games/Lyra/Lyra.uproject` are also accepted.
Perforce must be reachable and you
must be logged in (`p4 login`). Alternatively, initialize from the workspace root:

```sh
~/.local/bin/ugs init -Project=FortniteGame/FortniteGame.uproject
```

Use the **×** on any project tab to remove it from UGS. Removing the active project
opens another tab, or shows the empty state if it was the last project. Workspace files
are kept, and removed projects stay removed after restarting. Use **+** to add one again.
Finish or cancel a running sync/build before removing a project.

Multiple projects in the same workspace have separate tabs. Switching tabs selects
that project for the CLI as well. They still share workspace files and sync filters,
so finish or cancel a running job before adding, switching, or removing projects.

The tool links open Finder, Visual Studio Code, P4V, Terminal/ushell, and the Mac UBA
visualizer. Install those tools separately; ushell and UBA are taken from the selected
workspace. macOS may ask to allow Terminal automation the first time ushell is opened.
Generate Projects generates VS Code project files.

**Zen** opens ZenDashboard from the workspace. It is not checked in, so the first click
builds it with `RunUAT BuildTarget -Target=ZenDashboard`, the same as the editor's Zen
status bar does. The build appears in the log panel and the dashboard opens when it
succeeds. Later clicks open the built copy directly; rebuild after syncing engine changes.

When opening **ushell**, UGS looks for locally synced AutoSDKs in your Perforce workspaces
on this host and in common sibling SDK folders. It recognizes the host's AutoSDK setup
scripts, including an `AutoSDK` subfolder inside a workspace. If exactly one root is found
and `UE_SDKS_ROOT` is unset, the new shell sets it and prints the selected path.
Existing values from the terminal, `.bashrc`, or UGS's environment take precedence.
Multiple matching roots produce a message asking you to choose one explicitly. This only
affects the new ushell session; it does not edit shell configuration, sync SDKs, or change
the environment used by UGS builds.

Install Submit Tool downloads `submit-tool-mac` from the configured Horde server and
registers its app bundle in `~/Library/Preferences/com.perforce.p4v/customtools.xml`.
Restart P4V after installation. Mac archive extraction preserves executable permissions
and framework symlinks.

Installer options: `--no-build`, `--no-pin` (skip the Dock shortcut), `--prefix DIR`
(launchers), and `--app-dir DIR` (app bundle).
Set `UGS_WORKSPACE` to use binaries in another workspace, or `UGS_UI_PORT` to use another
port with `ugs-app` (quit the native app first when changing these overrides).
For a foreground server, run `~/.local/bin/ugs-ui -NoBrowser`;
Ctrl+C stops it. Desktop startup logs are in `~/Library/Logs/UnrealGameSync/ugs-ui.log`.

Linux installation remains available through `install-linux.sh`.
