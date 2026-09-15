# Toolbox-managed delivery with standard Windows MSI servicing

Toolbox owns normal delivery responsibility, not exclusive permission to call
Windows Installer. Windows Installed Apps uninstall and legitimate MSI
maintenance remain supported.

## Responsibilities

| Component | Responsibility |
| --- | --- |
| Toolbox | Discover releases, retain packages, install, update, repair, remove, persist and reconcile catalog state |
| Windows Installer | Service files and native registration through standard MSI operations, including external Windows uninstall |
| Managed application | Configure itself, save and shut down safely, delegate application updates to Toolbox |
| Preparation helper | Own the one-time transition from standalone installation to managed delivery |

Managed ECA must not replace its own application binaries or use the standalone
updater as a fallback when Toolbox is unavailable.

## Package contract

Use the ordinary manifest MSI route with `manualInstall=true`, an MSI path,
exact ProductCode and UpgradeCode, and the intended elevation policy.
ECA's supported package is a least-privilege per-user MSI.
`installedVersion.windowsMsiProductVersion=true` binds reported versions to
native MSI product versions.

ECA packages use standard MSI servicing without `installer.requiresToolbox`.
Maintenance does not require a running Toolbox process or caller authorization.

Package ownership checks must protect user files during migration without
blocking maintenance of an installed MSI product.

## Native execution and identity

Toolbox serializes MSI operations and cancels and awaits a tool's previous
operation before starting another. Completion requires an observed terminal
native result.

Installation checks declared ProductCode, UpgradeCode and the advertised MSI
ProductVersion. Exact-current Repair uses the retained current MSI, including
its PackageCode and native context, not Latest. Removal targets the actual
registered product. Ambiguous registration or unavailable identity evidence is
not permission to proceed.

An observed native exit 0 and the expected registration are required for the
normal success path. Cancellation, process loss, native error, reboot-required
results and persistence failures must not become optimistic success or an
automatic retry.

Interrupted-operation reconciliation must distinguish observing present native
state from proving that an earlier operation completed. Uncertain operations
retain their durable intent for recovery.

## External Windows servicing

Windows Installed Apps may uninstall ECA without asking Toolbox for permission.
Standard MSI repair is also legitimate.

On refresh and restart, Toolbox reconciles the catalog against native
registration. External removal must clear the installed presentation and allow
a subsequent ordinary installation. External maintenance must not leave the
catalog claiming an obsolete installed version or identity.

An external uninstall is an observed native state change, not a successful
Toolbox uninstall operation.

## Application startup and data

Managed ECA startup preserves embedded delivery identity checks and routes its
updates to Toolbox. It does not require or create a Toolbox authorization gate.

The preparation helper owns backups, path validation, safe shutdown and recovery
for the transition from standalone installation to managed delivery.
