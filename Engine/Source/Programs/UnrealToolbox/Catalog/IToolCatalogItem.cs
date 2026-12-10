// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	/// <summary>
	/// Describes a tool available to be installed
	/// </summary>
	public interface IToolCatalogItem
	{
		/// <summary>
		/// Identifier for the tool
		/// </summary>
		ToolId Id { get; }

		/// <summary>
		/// Name of the tool
		/// </summary>
		string Name { get; }

		/// <summary>
		/// Description for the tool
		/// </summary>
		string Description { get; }

		/// <summary>
		/// Latest available version of the tool
		/// </summary>
		ToolDeploymentInfo? Latest { get; }

		/// <summary>
		/// Whether the latest deployment has been refreshed from its marketplace and can be installed
		/// </summary>
		bool IsInstallReady { get; }

		/// <summary>Whether the latest release is retained metadata rather than a live source result.</summary>
		bool IsLatestCached => false;

		/// <summary>A user-safe error from the last check of this tool's marketplace metadata.</summary>
		string? MarketplaceRefreshError => null;

		/// <summary>Whether a package-owned installation must complete or recover before other operations.</summary>
		bool IsInstallHandoffPending => false;

		/// <summary>Whether the owned MSI worker proved native mutation did not start and permits an explicit retained-package retry.</summary>
		bool IsOwnedMsiRetryPending => false;

		/// <summary>
		/// The current tool deployment
		/// </summary>
		CurrentToolDeploymentInfo? Current { get; }

		/// <summary>
		/// Whether a fresh install can choose a managed tools root.
		/// </summary>
		bool SupportsManagedRootSelection => false;

		/// <summary>Whether this tool supports a persisted automatic update preference.</summary>
		bool SupportsAutoUpdateOverride => false;

		/// <summary>The confirmed preference, or null to follow Toolbox settings.</summary>
		bool? AutoUpdateOverride => null;

		/// <summary>Why automatic updates are suspended without changing the saved choice.</summary>
		string? AutoUpdatePolicyReason => null;

		/// <summary>
		/// The retained root for managed deployments, if known.
		/// </summary>
		string? ManagedToolsRoot => null;

		/// <summary>
		/// Error describing an unusable persisted deployment location, if any.
		/// </summary>
		string? LifecycleError => null;

		/// <summary>Whether a completed result is waiting for a durable state write.</summary>
		bool CanRetrySaving => false;

		/// <summary>Persists the completed result after validating MSI registration where required, without rerunning installation or removal. Allows cleanup after the write succeeds.</summary>
		Task RetrySavingAsync() => Task.CompletedTask;

		/// <summary>Whether the recorded managed deployment location can be checked again.</summary>
		bool CanRecheckLocation => false;

		/// <summary>Revalidates the recorded location and reloads its manifest when available.</summary>
		Task RecheckLocationAsync() => Task.CompletedTask;

		/// <summary>Whether the recorded managed folder supports ownership inspection.</summary>
		bool SupportsFolderOwnershipRecovery => false;

		/// <summary>Inspects ownership, or explicitly adopts a validated legacy Toolbox folder.</summary>
		Task<ToolFolderOwnershipResult> CheckFolderOwnershipAsync(bool adopt = false, CancellationToken cancellationToken = default)
			=> Task.FromResult(new ToolFolderOwnershipResult("blocked", "This tool does not support managed folder recovery."));

		/// <summary>Whether a missing deployment can be forgotten without uninstalling an application.</summary>
		bool CanForgetInstallation => false;

		/// <summary>Forgets the confirmed deployment record. Rejects changed or unsafe installation state.</summary>
		Task ForgetInstallationAsync(CurrentToolDeploymentInfo expectedDeployment)
			=> Task.FromException(new NotSupportedException("This installation cannot be forgotten."));

		/// <summary>Whether an interrupted installation can be discarded because Toolbox can neither verify its package nor download that release again.</summary>
		bool CanDiscardInterruptedInstallation => false;

		/// <summary>Forgets the interrupted installation without running its installer, so the current release can be installed. Only the Toolbox UI offers this, after the user confirms.</summary>
		Task DiscardInterruptedInstallationAsync()
			=> Task.FromException(new NotSupportedException("This tool has no interrupted installation to discard."));

		/// <summary>Whether the interrupted installation's kept package changed or went missing since Toolbox verified it, rather than being unverifiable from the start.</summary>
		bool IsInterruptedInstallationPackageChanged => false;

		/// <summary>Whether the current deployment can be removed without its uninstall command, because the msiexec rule refused that command.</summary>
		bool CanRemoveWithoutUninstallCommand => false;

		/// <summary>
		/// The argument of the current deployment's uninstall command that the msiexec rule refuses, for the confirmation text. Null when the command
		/// is not refused, or when it is refused for lacking an uninstall by product code rather than for one argument.
		/// </summary>
		string? RefusedUninstallArgument => null;

		/// <summary>
		/// Removes the current deployment's files and record without running its refused uninstall command. Completes once the removal is queued.
		/// Only the Toolbox UI offers this, after the user confirms.
		/// </summary>
		Task RemoveWithoutUninstallCommandAsync(CurrentToolDeploymentInfo expectedDeployment)
			=> Task.FromException(new NotSupportedException("This tool cannot be removed without its uninstall command."));

		/// <summary>
		/// Version reported by the installed tool through an opt-in version probe, if available.
		/// This does not change Toolbox's recorded deployment.
		/// </summary>
		string? ObservedVersion => null;

		/// <summary>Transient application process status, or null when no installed application is declared.</summary>
		ToolRuntimeStatus? RuntimeStatus => null;

		/// <summary>External application evidence, separate from managed deployment ownership.</summary>
		ToolOwnedToolInfo? ToolOwned => null;

		/// <summary>Whether the trusted source has confirmed installation, retaining eligibility during unknown observations.</summary>
		bool IsNoticeEligible => Current != null || ToolOwned?.Observation.LastConfirmedPresence == ExternalToolPresence.Present;

		/// <summary>Refreshes external installation evidence without running the application or an installer.</summary>
		Task RefreshStatusAsync(CancellationToken cancellationToken) => Task.CompletedTask;

		/// <summary>Prepares a concrete official host-install plan without mutation.</summary>
		Task<ExternalHostInstallPlan?> PrepareHostInstallAsync(CancellationToken cancellationToken)
			=> Task.FromResult<ExternalHostInstallPlan?>(null);

		/// <summary>Prepares a source-bound update for explicit confirmation.</summary>
		Task<ExternalHostInstallPlan?> PrepareHostUpdateAsync(CancellationToken cancellationToken)
			=> Task.FromResult<ExternalHostInstallPlan?>(null);

		/// <summary>Prepares an explicitly selected reviewed route. Copilot accepts 'npm' as an alternative to its native default.</summary>
		Task<ExternalHostInstallPlan?> PrepareHostInstallAsync(string routeId, CancellationToken cancellationToken)
			=> routeId == "default" ? PrepareHostInstallAsync(cancellationToken) : Task.FromResult<ExternalHostInstallPlan?>(null);

		/// <summary>Requests the exact confirmed plan through the catalog's existing operation owner.</summary>
		Task<bool> RequestHostInstallAsync(ExternalHostInstallPlan plan, Guid? confirmedPreviousOperation = null, CancellationToken cancellationToken = default)
			=> Task.FromResult(false);

		/// <summary>Dismisses the matching failed owner attempt without changing installation evidence or Activity history.</summary>
		Task<bool> DismissOwnerFailureAsync(Guid operationId, CancellationToken cancellationToken = default) => Task.FromResult(false);

		/// <summary>Requests owner setup or confirmed removal. Removal requires the snapshot key the user confirmed. An uncertain earlier handoff requires its current operation ID as explicit retry confirmation.</summary>
		Task<bool> RequestOwnerOperationAsync(ExternalToolOperationKind kind, string expectedRevision, Guid? confirmedPreviousOperation = null, bool confirmedRemoval = false, string? expectedSnapshotKey = null, CancellationToken cancellationToken = default)
			=> Task.FromResult(false);

		/// <summary>Requests owner setup for an MCP client. Only the owner's setup page opens. An owner install command is refused without starting.</summary>
		Task<bool> RequestOwnerSetupFromMcpAsync(string expectedRevision, Guid? confirmedPreviousOperation, string? expectedSnapshotKey, CancellationToken cancellationToken = default)
			=> Task.FromResult(false);

		/// <summary>
		/// Pending tool deployment, if an install or uninstall operation 
		/// </summary>
		PendingToolDeploymentInfo? Pending { get; }

		/// <summary>
		/// Source provenance information for this tool, if known
		/// </summary>
		ToolSourceInfo? Source { get; }

		/// <summary>Whether the retained source identity has not been verified by its marketplace.</summary>
		bool SourceIdentityUnverified => false;

		/// <summary>
		/// Optional marketplace-supplied icon data for display before installation.
		/// Existing implementations without marketplace icon support return no data.
		/// </summary>
		byte[]? MarketplaceIcon => null;

		/// <summary>
		/// Display names of tools this tool depends on
		/// </summary>
		IReadOnlyList<string> DependencyNames { get; }

		/// <summary>
		/// Display names of installed tools that depend on this tool.
		/// When non-empty, this tool cannot be uninstalled.
		/// </summary>
		IReadOnlyList<string> RequiredByNames { get; }

		/// <summary>
		/// Tool extensions declared by the current installed deployment.
		/// </summary>
		IReadOnlyList<ToolExtensionInfo> ToolExtensions { get; }

		/// <summary>
		/// Whether this tool is pinned by the user
		/// </summary>
		bool IsPinned { get; }

		/// <summary>
		/// Order in which the tool was pinned (lower values pinned first)
		/// </summary>
		int PinOrder { get; }

		/// <summary>
		/// Callback for the item state changing
		/// </summary>
		event Action? OnItemChanged;

		/// <summary>
		/// Cancel any pending installation
		/// </summary>
		void Cancel();

		/// <summary>
		/// Start installing this tool or updating it to the latest version
		/// </summary>
		void Install();

		/// <summary>
		/// Start installing this tool at the requested managed tools root.
		/// </summary>
		Task InstallAsync(ManagedToolInstallRequest request)
		{
			return Task.FromException(new NotSupportedException("This tool does not support selecting a managed install location."));
		}

		/// <summary>
		/// Start uninstalling this tool
		/// </summary>
		void Uninstall();

		/// <summary>
		/// Whether Toolbox already knows that installing, updating or removing this tool runs a Windows installer or an elevated process.
		/// MCP requests for those operations are refused, so the user runs them in Toolbox.
		/// </summary>
		bool RunsWindowsInstallerOrElevates => false;

		/// <summary>
		/// Starts <see cref="Install"/> for an MCP client. The operation fails before anything starts if it would run a Windows installer or an elevated process.
		/// </summary>
		void InstallFromMcp() => throw new NotSupportedException("This tool does not accept installation requests through MCP.");

		/// <summary>
		/// Starts <see cref="Uninstall"/> for an MCP client. The operation fails before anything starts if it would run a Windows installer or an elevated process.
		/// </summary>
		void UninstallFromMcp() => throw new NotSupportedException("This tool does not accept removal requests through MCP.");

		/// <summary>The installation identity used by a confirmed removal, or null when unsupported.</summary>
		ToolRemovalSnapshot? RemovalSnapshot => null;

		/// <summary>Queues removal only if the confirmed installation still matches.</summary>
		Task UninstallAsync(ToolRemovalSnapshot expected, CancellationToken cancellationToken = default)
			=> Task.FromException(new NotSupportedException("This tool does not support confirmed removal."));

		/// <summary>Whether native Repair can be requested for the current manifest MSI.</summary>
		bool CanRepair => false;

		/// <summary>Repairs the current retained MSI without updating its deployment.</summary>
		void Repair() { }

		/// <summary>
		/// Gets the current deployment when no operation or lifecycle error blocks it and its directory is available and is not a link.
		/// </summary>
		bool TryGetOperationDeployment(out CurrentToolDeploymentInfo? deployment)
		{
			CurrentToolDeploymentInfo? current = Current;
			if (Pending is { Failed: false }
				|| current?.Dir == null
				|| !String.IsNullOrWhiteSpace(LifecycleError)
				|| !DirectoryReference.Exists(current.Dir)
				|| ManagedToolStorage.IsReparsePoint(current.Dir.FullName))
			{
				deployment = null;
				return false;
			}
			deployment = current;
			return true;
		}

		/// <summary>
		/// Run this tool using its resolved saved selection, or its sole profile when no selection has been saved.
		/// Does nothing when the saved profile is unavailable or explicit profile selection is required.
		/// </summary>
		void Run();

		/// <summary>Requests graceful closure, then asks for explicit Force Close approval if the application remains running.</summary>
		Task<ToolCloseResult> CloseAsync(Func<ToolCloseReason, CancellationToken, Task<bool>> confirmForceClose, CancellationToken cancellationToken = default)
			=> Task.FromResult(new ToolCloseResult(false, "This catalog source cannot identify the application's process."));

		/// <summary>
		/// Open the directory containing the installed tool
		/// </summary>
		void OpenDirectory();
	}

	record class ToolLaunchProfileId
	{
		public ToolDeploymentId? DeploymentId { get; init; }
		public ExternalToolProfileIdentity? ExternalIdentity { get; init; }
		public string? CommandKey { get; init; }
		public int? ToolDefinedIndex { get; init; }
		public ProjectContextId? ProjectContextId { get; init; }
	}

	record class ToolLaunchProfile
	{
		public required ToolLaunchProfileId Id { get; init; }
		public required string Name { get; init; }
		public required ToolCommand Command { get; init; }
	}

	interface IToolProfileCatalogItem : IToolCatalogItem
	{
		/// <summary>Current application metadata for profiles and dialog snapshots. Execution revalidates it.</summary>
		ToolLaunchContext? GetLaunchContext()
			=> Current is { Dir: not null } current ? ToolLaunchContext.FromDeployment(Id, current) : null;

		/// <summary>Revalidates the application context without fabricating a managed deployment.</summary>
		bool TryGetLaunchContext(out ToolLaunchContext? context, out string? error)
		{
			context = TryGetOperationDeployment(out CurrentToolDeploymentInfo? current) && current is { Dir: not null }
				? ToolLaunchContext.FromDeployment(Id, current) : null;
			error = context == null ? "The application is unavailable or an operation is in progress." : null;
			return context != null;
		}

		/// <summary>Revalidates and runs a declared popup action against the captured application context.</summary>
		bool RunPopupCommand(ToolLaunchContext expectedContext, ToolCommand command, out string? error)
		{
			error = "This tool source does not support popup launch.";
			return false;
		}

		/// <summary>
		/// Whether a saved profile selection resolves, or this tool has one profile and no saved selection.
		/// This describes profile availability only and does not indicate whether launching is currently permitted during an install or uninstall operation.
		/// </summary>
		bool CanRun { get; }

		/// <summary>
		/// Whether this tool has a saved selection, including one that is currently unavailable.
		/// </summary>
		bool HasSavedProfileSelection { get; }

		/// <summary>
		/// The currently resolved launch profile. A missing saved selection never falls back to another profile.
		/// </summary>
		ToolLaunchProfile? SelectedProfile { get; }

		/// <summary>
		/// Saves a current profile as this tool's launch selection without launching it.
		/// </summary>
		void SelectProfile(ToolLaunchProfileId profileId);

		/// <summary>
		/// Gets the available launch profiles.
		/// </summary>
		IReadOnlyList<ToolLaunchProfile> GetProfiles();

		/// <summary>
		/// Runs the identified profile if it is still available and no install or uninstall operation is in progress.
		/// </summary>
		/// <returns>True if the profile was launched. Returns false if the profile is unavailable, no runnable command exists, an install or uninstall is in progress, or the launch attempt fails.</returns>
		bool RunProfile(ToolLaunchProfileId profileId);

		/// <summary>Runs the profile with a failure description when the tool source provides one.</summary>
		bool RunProfile(ToolLaunchProfileId profileId, out string? error)
		{
			error = null;
			return RunProfile(profileId);
		}

		/// <summary>
		/// Runs the profile for an MCP request. Toolbox refuses a command that starts msiexec directly, in any form, including product-code removal.
		/// A source that cannot apply that rule refuses every MCP launch.
		/// </summary>
		bool RunProfileFromMcp(ToolLaunchProfileId profileId, out string? error)
		{
			error = "This tool source does not support launch through MCP. Launch it in Unreal Toolbox.";
			return false;
		}

		/// <summary>Requests one detached terminal handoff, not proof that the native child has started.</summary>
		TerminalLaunchResult RunProfileInTerminal(ToolLaunchProfileId profileId, string? workingDirectory)
			=> new TerminalLaunchResult(false, "This tool source does not support terminal launch.");
	}

	/// <summary>
	/// Indicates the kind of source a tool originates from
	/// </summary>
	public enum ToolSourceKind
	{
		/// <summary>Horde server</summary>
		Horde,

		/// <summary>GitHub marketplace</summary>
		GitHub,

		/// <summary>UnrealGameSync Perforce marketplace</summary>
		UnrealGameSync,

		/// <summary>External marketplace</summary>
		External
	}

	/// <summary>
	/// Describes where a tool originates from
	/// </summary>
	/// <param name="Kind">The source kind</param>
	/// <param name="Detail">Human-readable detail such as server hostname or marketplace name</param>
	public record class ToolSourceInfo(ToolSourceKind Kind, string Detail);

	/// <summary>
	/// Request for a managed tool installation.
	/// </summary>
	/// <param name="ManagedToolsRoot">Root directory where Toolbox manages the tool.</param>
	public sealed record class ManagedToolInstallRequest(string ManagedToolsRoot);

	/// <summary>Confirmed ownership evidence from the catalog. Inspection never creates an ownership marker.</summary>
	public sealed record ToolFolderOwnershipResult(string State, string Message, string? ToolDirectory = null, bool CanAdopt = false, bool CanForgetMissingInstallation = false);

	/// <summary>
	/// Information about a particular tool deployment
	/// </summary>
	/// <param name="Id">Identifier for the deployment</param>
	/// <param name="Version">Version number for this deployment</param>
	public record class ToolDeploymentInfo(ToolDeploymentId Id, string Version);

	/// <summary>
	/// Information about an installed tool deployment
	/// </summary>
	/// <param name="Id">Identifier for the deployment</param>
	/// <param name="Version">Version number for this deployment</param>
	/// <param name="Dir">Directory containing the tool, or null when the recorded deployment location is unavailable.</param>
	/// <param name="Config">Configuration for the tool</param>
	public record class CurrentToolDeploymentInfo(ToolDeploymentId Id, string Version, DirectoryReference? Dir, ToolConfig Config) : ToolDeploymentInfo(Id, Version);

	/// <summary>
	/// Information about a pending tool installation
	/// </summary>
	/// <param name="Failed">Whether the installation failed</param>
	/// <param name="Message">Current status message</param>
	/// <param name="Deployment">Information about the pending deployment</param>
	/// <param name="ShowLogLink">Whether to show a link to the log</param>
	public record class PendingToolDeploymentInfo(bool Failed, string? Message, ToolDeploymentInfo? Deployment, bool ShowLogLink = false);

	/// <summary>
	/// Tool extension projected from an installed tool's manifest.
	/// </summary>
	public record class ToolExtensionInfo
	{
		/// <summary>
		/// Owning tool id.
		/// </summary>
		public ToolId ToolId { get; init; }

		/// <summary>
		/// Owning tool display name.
		/// </summary>
		public string ToolName { get; init; } = String.Empty;

		/// <summary>
		/// Owning tool deployment directory.
		/// </summary>
		public DirectoryReference? ToolDir { get; init; }

		/// <summary>
		/// Remote source name for extensions not declared by an installed local tool.
		/// </summary>
		public string? SourceName { get; init; }

		/// <summary>
		/// External host or runtime.
		/// </summary>
		public string Host { get; init; } = String.Empty;

		/// <summary>
		/// Extension kind within the host.
		/// </summary>
		public string Kind { get; init; } = String.Empty;

		/// <summary>
		/// Stable extension identity within the host and kind.
		/// </summary>
		public string Id { get; init; } = String.Empty;

		/// <summary>
		/// Human-readable extension name.
		/// </summary>
		public string DisplayName { get; init; } = String.Empty;

		/// <summary>
		/// Optional description.
		/// </summary>
		public string? Description { get; init; }

		/// <summary>
		/// Extension author name.
		/// </summary>
		public string? AuthorName { get; init; }

		/// <summary>
		/// Extension author email address.
		/// </summary>
		public string? AuthorEmail { get; init; }

		/// <summary>
		/// Extension package source URL.
		/// </summary>
		public string? PackageSourceUrl { get; init; }

		/// <summary>
		/// Extension package source reference.
		/// </summary>
		public string? PackageSourceRef { get; init; }

		/// <summary>
		/// Extension keywords.
		/// </summary>
		public IReadOnlyList<string> Keywords { get; init; } = Array.Empty<string>();

		/// <summary>
		/// Extension repository URL.
		/// </summary>
		public string? RepositoryUrl { get; init; }

		/// <summary>
		/// Extension homepage URL.
		/// </summary>
		public string? HomepageUrl { get; init; }

		/// <summary>
		/// Extension license.
		/// </summary>
		public string? License { get; init; }

		/// <summary>
		/// Extension category.
		/// </summary>
		public string? Category { get; init; }

		/// <summary>
		/// Relative icon path, if applicable.
		/// </summary>
		public string? Icon { get; init; }

		/// <summary>
		/// Required, recommended, or optional.
		/// </summary>
		public string Policy { get; init; } = "optional";

		/// <summary>
		/// Toolbox ownership level.
		/// </summary>
		public string Management { get; init; } = "informational";

		/// <summary>
		/// Expected version, if known.
		/// </summary>
		public string? Version { get; init; }

		/// <summary>
		/// Host-specific profile or scope, if applicable.
		/// </summary>
		public string? Profile { get; init; }

		/// <summary>
		/// Host-specific string parameters for configured adapters.
		/// </summary>
		public IReadOnlyDictionary<string, string> Parameters { get; init; } = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);

		/// <summary>
		/// Relative packaged source path, if applicable.
		/// </summary>
		public string? SourcePath { get; init; }

		/// <summary>
		/// Optional setup URL.
		/// </summary>
		public string? SetupUrl { get; init; }

		/// <summary>
		/// Optional support URL.
		/// </summary>
		public string? SupportUrl { get; init; }
	}
}
