# Configure Pre-Release guidance

Toolbox reads deployment settings from `Deploy.json` beside the application binary.
The Pre-Release dialog uses neutral text when the optional `preRelease` section is absent or null.
The same defaults apply on Windows and macOS.

Set `telemetry.buildChannel` to `pre-release` to identify a Pre-Release deployment.
Telemetry collection can remain disabled.
This setting selects the badge and channel labels without enabling telemetry.

Add the following optional section to use your organization's support destination and Release instructions:

```json
{
	"telemetry": {
		"enabled": false,
		"buildChannel": "pre-release"
	},
	"preRelease": {
		"sourceNote": "Preview tools come from the studio feed.",
		"supportUrl": "https://support.example.com/toolbox",
		"releaseGuidance": "Install the Release package from the studio software portal."
	}
}
```

Merge these sections into your existing deployment settings.
Replace the example support address and text before packaging.
Use your organization's support destination or Epic Developer Support when that service applies to your users.

- `sourceNote` adds an optional paragraph below the general explanation. Empty text hides the paragraph.
- `supportUrl` supplies the Report an issue link. Use an absolute HTTP, HTTPS, or `mailto` URI. Include a host or email address. A missing or unsupported destination hides the link and shows contact guidance.
- `releaseGuidance` supplies the How to use Release instructions. Empty text uses guidance for the configured support link or the team that provided Toolbox.

The badge, headline, general explanation, and dismissal behavior are shared across deployments.
The internal Pre-Release profile supplies its own source note and support link.
Public deployment profiles contain neither internal detail.
Keep these settings beside the binary. They are not per-user preferences.

The green glow follows Windows animation effects and macOS Reduce Motion settings.
Toolbox checks for preference changes once per second while its window is active.
The glow stops when the window deactivates or closes.

If saved introduction settings contain invalid JSON, Toolbox preserves a `.corrupt-*` backup and creates fresh state.
Dismissal then persists across restarts.
If recovery fails, the explanation remains available from the badge without opening automatically.
