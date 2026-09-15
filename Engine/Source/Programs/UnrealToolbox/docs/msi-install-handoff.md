# MSI installation handoff

`installer.installHandoff` is an opt-in package-owned installation coordinator.
The tool remains an MSI-managed product. No tool-specific migration logic belongs
in Toolbox.

```json
{
  "manualInstall": true,
  "installer": {
    "type": "msi",
    "path": "Application.msi",
    "productCode": "{AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE}",
    "installHandoff": "Setup.exe"
  },
  "runCommand": { "fileName": "Application.exe" }
}
```

The coordinator must be a contained, existing `.exe`, without linked ancestors.
`manualInstall` must be true. `hidden` and `requiresElevation` must be false or
absent. An MSI declaration still cannot contain install, update or uninstall
commands. Older Toolbox versions reject the new field rather than bypass it.

Toolbox validates the MSI identity and invokes the coordinator without a shell:

```text
Setup.exe --toolbox-install <absolute-msi-path> --product-code <normalized-product-code>
```

The package owns the entire install or update, including consent, backup,
native MSI invocation, post-install cutover and durable recovery. It must:

- Return zero only after the full operation completes, not when an installer starts.
- Keep recovery outside the staging directory and serialize its own processes
  across Toolbox restarts.
- Resume or safely restore after interruption when invoked again with the same
  package. Never infer completion solely from MSI registration.
- Preserve user work and refuse unknown installation identities or unsafe paths.
- Handle native elevation in its own user-facing flow without elevating the whole
  coordinator or silently changing the user whose state is migrated.

Toolbox holds its existing MSI semaphore throughout the handoff, waits for terminal
exit, and verifies the declared installed MSI before committing catalog state.
An interrupted or failed handoff retains its lifecycle intent and staged package.
An explicit retry of that release reuses the retained coordinator. Automatic
updates, launch, uninstall and cleanup do not bypass the recovery record.
A newer marketplace release cannot replace an unfinished handoff.

Without `installHandoff`, Toolbox invokes the MSI directly.

## Platform boundary

The handoff executable and argument contract are Windows/MSI-specific.
