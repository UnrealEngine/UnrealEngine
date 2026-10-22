# Managed portable tools

A Windows archive can declare stable launchers in `Toolbox.json`. Toolbox owns
the selected deployment, command aliases, Start menu shortcuts and startup
preference. The application owns its data and any migration from an older
installer.

```json
{
  "runCommand": { "fileName": "ExampleApp.exe" },
  "launchers": {
    "app": {
      "command": { "fileName": "ExampleApp.exe" },
      "startMenuName": "Example App"
    },
    "console": {
      "command": { "fileName": "ExampleApp.Console.exe" },
      "commandAlias": "example-app"
    },
    "startup": {
      "command": { "fileName": "ExampleApp.exe", "arguments": ["--tray"] },
      "startup": true
    }
  }
}
```

Keep launcher IDs stable across versions. Each launcher declares a direct
command. Launcher declarations cannot use command profiles, workspace expansion
or terminal helpers. They apply to Toolbox-managed archives, not MSI packages
or tool-owned descriptors.

Toolbox creates aliases under its data directory's `Commands` folder and adds
that folder to the user PATH. Start menu shortcuts appear under `Unreal Toolbox`.
Existing files and user edits are preserved. Uninstall removes only registrations
whose content still matches Toolbox's ownership record.

## Activation and migration

An archive without install, update or uninstall commands uses this sequence:

1. Prepare missing stable registrations.
2. Save the candidate as `Current` in `Tools.json`, with setup marked pending.
3. Run the optional `postInstallCommand` from the selected deployment.
4. Restore any registrations removed by migration and remove obsolete owned entries.
5. Save completion.

The selected deployment is saved before Toolbox exposes it in memory or starts
the finalization command. Stable launchers resolve this durable `Current` through
the Toolbox CLI. They do not maintain a second active-version file and work when
the Toolbox UI is closed.

Use `postInstallCommand` for application-specific migration that requires a
durable replacement before removing the old installation. The command must be
safe to retry. It must recognize migration that already completed and preserve
application data.

If finalization fails or is cancelled, Toolbox retains `Current` and reports a
retryable setup failure. Manual retry uses that retained package without another
download, extraction or uninstall. Automatic updates wait for finalization to
complete. A newer catalog release does not replace the pending package.

Toolbox holds an operation lock during update and uninstall. Managed launches
hold a compatible read lock in an independent CLI process until the launched
process exits, including when the Toolbox GUI closes or restarts. An active launch
therefore prevents replacement and cleanup of its package.

## Application integration

These local CLI commands do not require the Toolbox UI:

```text
UnrealToolbox.Cli tool resolve <tool-id> <launcher-id>
UnrealToolbox.Cli tool run <tool-id> <launcher-id> -- <arguments>
UnrealToolbox.Cli tool startup status <tool-id> <launcher-id>
UnrealToolbox.Cli tool startup set <tool-id> <launcher-id> --enabled true|false
```

`resolve` returns JSON with `schema`, `toolId`, `launcherId`, `deploymentId` and
`directory`. `run` preserves the caller's working directory unless the manifest
declares one. It inherits console streams and returns the child's exit code.

Declaring `startup: true` makes a launcher eligible for startup. It does not
enable startup. Applications set that preference through the CLI. Migration can
adopt an existing Startup file with `--external-trigger <absolute-path>` to avoid
creating a second trigger. The trigger must delegate through the startup-aware
launch path so disabling startup takes effect. Windows startup disablement is
also respected.

For a custom Toolbox data directory, these commands accept `--data-dir <path>`.
Toolbox also supplies `UNREAL_TOOLBOX_DATA_DIR` and `UNREAL_TOOLBOX_CLI` to managed
child processes. Applications must validate the CLI before using an inherited
path across elevation.

The existing resident-host `tool status` and `tool update` commands have a
separate contract. See [tool update CLI](tool-update-cli.md).

Publish packages that require these declarations only to clients running a
qualified compatible Toolbox build. For Roost, use the existing bundle
configuration to keep older clients on their compatible package until the host
rollout completes. Registration behavior described here is Windows-specific. Source and
unit tests do not establish signed-package or installed-user qualification.
