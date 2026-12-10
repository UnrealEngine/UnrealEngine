// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>A fixed host refusal whose message is safe for local guidance and diagnostics.</summary>
	public sealed class ExternalHostInstallRefusedException : InvalidOperationException
	{
		internal bool AlreadyUpToDate { get; init; }
		internal bool UpdatePostponed { get; init; }

		internal ExternalHostInstallRefusedException(string message) : base(message)
		{
		}
	}

	/// <summary>A confirmed, source-bound installation plan. Preparing a plan never installs prerequisites.</summary>
	public sealed class ExternalHostInstallPlan
	{
		readonly string? _confirmationPackageIdentity;

		/// <summary>Stable catalog item identity.</summary>
		public string ToolId { get; }
		/// <summary>Reviewed fixed adapter.</summary>
		public string AdapterId { get; }
		/// <summary>Confirmed integration revision.</summary>
		public string IntegrationRevision { get; }
		/// <summary>Confirmed descriptor and source fingerprint.</summary>
		public string SnapshotKey { get; }
		/// <summary>Official distribution source.</summary>
		public string Source { get; }
		/// <summary>Exact package or artifact identity.</summary>
		public string PackageIdentity { get; }
		/// <summary>Installation scope and destination.</summary>
		public string Scope { get; }
		/// <summary>Dependencies checked before execution.</summary>
		public string Prerequisites { get; }
		/// <summary>Installation evidence required afterward.</summary>
		public string ExpectedResult { get; }
		/// <summary>Why this particular route cannot currently execute.</summary>
		public string? UnavailableReason { get; }
		/// <summary>Whether the plan has all required prerequisites.</summary>
		public bool CanInstall => UnavailableReason == null;
		/// <summary>Expiry requires a fresh confirmation without changing an already admitted operation.</summary>
		public DateTimeOffset ExpiresAt { get; }
		/// <summary>The plan upgrades a selected existing installation rather than acquiring one.</summary>
		public bool IsUpdate { get; }
		/// <summary>Evidence retained after the adapter checks its official distribution source.</summary>
		public string? VerifiedArtifactSourceDetails { get; }
		/// <summary>The adapter checked the official source, independently of later download verification.</summary>
		public bool HasVerifiedArtifactSource => VerifiedArtifactSourceDetails != null;
		/// <summary>The checks that the selected installer will perform after confirmation.</summary>
		public string DownloadVerificationSummary { get; }
		/// <summary>The source explicitly provides no download checksum.</summary>
		public bool DownloadVerificationUnavailable { get; }
		/// <summary>Detailed source, scope, prerequisites and verification requirements.</summary>
		public string Summary => $"Source: {Source}\nPackage: {PackageIdentity}\nScope: {Scope}\nPrerequisites: {Prerequisites}\nResult: {ExpectedResult}" + (UnavailableReason == null ? String.Empty : $"\nUnavailable: {UnavailableReason}");
		/// <summary>Full source and known destination for a user confirmation.</summary>
		public string ConfirmationDetails => $"Source: {Source}" + (InstallationPath == null ? String.Empty : $"\nInstallation: {InstallationPath}")
			+ (VerifiedArtifactSourceDetails == null ? String.Empty : $"\n{VerifiedArtifactSourceDetails}");
		internal string ConfirmationSummary
		{
			get
			{
				string source = Source switch
				{
					"winget source winget" => "Windows Package Manager (winget)",
					"winget source msstore" => "Microsoft Store",
					"https://registry.npmjs.org" => "npm (registry.npmjs.org)",
					"Homebrew cask, homebrew/cask" => "Homebrew (homebrew/cask)",
					_ => Uri.TryCreate(Source, UriKind.Absolute, out Uri? uri) && uri.Scheme == Uri.UriSchemeHttps ? uri.Host : Source,
				};
				string action = IsUpdate ? $"Update: {_confirmationPackageIdentity ?? PackageIdentity}" : $"{Scope}\nYou may need to sign in when you open the app.";
				if (!IsUpdate && _confirmationPackageIdentity != null)
				{
					action = $"Version: {_confirmationPackageIdentity}";
				}
				return $"Source: {source}\n{action}"
					+ (UnavailableReason == null ? String.Empty : $"\n{UnavailableReason}");
			}
		}
		internal string? InstallationPath { get; }
		internal object State { get; }

		internal ExternalHostInstallPlan(ToolOwnedToolDescriptor descriptor, string snapshotKey, string source, string packageIdentity,
			string scope, string prerequisites, string expectedResult, object state, string? unavailableReason = null, bool isUpdate = false,
			string? installationPath = null, string? confirmationPackageIdentity = null, string? verifiedArtifactSourceDetails = null,
			string? downloadVerificationSummary = null, bool downloadVerificationUnavailable = false)
		{
			ToolId = descriptor.Id;
			AdapterId = descriptor.ExternalInstallation!.AdapterId!;
			IntegrationRevision = descriptor.Revision;
			SnapshotKey = snapshotKey;
			Source = source;
			PackageIdentity = packageIdentity;
			Scope = scope;
			Prerequisites = prerequisites;
			ExpectedResult = expectedResult;
			State = state;
			UnavailableReason = unavailableReason;
			IsUpdate = isUpdate;
			InstallationPath = installationPath;
			_confirmationPackageIdentity = confirmationPackageIdentity;
			VerifiedArtifactSourceDetails = verifiedArtifactSourceDetails;
			DownloadVerificationUnavailable = downloadVerificationUnavailable;
			DownloadVerificationSummary = (downloadVerificationUnavailable ? "⚠ " : "○ ")
				+ (downloadVerificationSummary ?? "Download will be verified before installation.");
			ExpiresAt = DateTimeOffset.UtcNow.AddMinutes(10);
		}
	}

	/// <summary>Evidence about one concrete installation, independent of provider or authentication state.</summary>
	public sealed record ExternalHostInstallation(string Id, string LauncherPath, string Source, string? PackageIdentity = null,
		string? Version = null, string? RuntimePath = null, string? PackagePath = null, bool IsUsable = true, string? Error = null)
	{
		/// <summary>The application's own version when its package uses a separate version scheme.</summary>
		public string? ApplicationVersion { get; init; }
		/// <summary>The registered Windows package entry used to preserve application identity at launch.</summary>
		public string? ApplicationUserModelId { get; init; }
		/// <summary>Native launchers from the same verified package, including its other architectures.</summary>
		public IReadOnlyList<string> RuntimeExecutablePaths { get; init; } = Array.Empty<string>();
		/// <summary>Node wrapper entrypoints retained for process detection when a native launcher is selected.</summary>
		public IReadOnlyDictionary<string, string> RuntimeScriptPaths { get; init; } = new Dictionary<string, string>();
		/// <summary>The registered Windows package version identifies the update artifact.</summary>
		[System.Text.Json.Serialization.JsonIgnore]
		public bool UsesPackageVersion => Source == "Windows registered package";
		/// <summary>The application version shown to users, excluding a distinct package or runtime version.</summary>
		[System.Text.Json.Serialization.JsonIgnore]
		public string? DisplayVersion => ApplicationVersion ?? (UsesPackageVersion ? null : Version);
	}

	/// <summary>Installer execution outcome. Fresh catalog observation is still required for success.</summary>
	public sealed record ExternalHostInstallExecutionResult(int ExitCode, bool CompletionTracked = true, string? Message = null);

	/// <summary>Reviewed adapter behavior consumed only through the catalog operation owner.</summary>
	public interface IExternalHostInstallAdapterResolver
	{
		/// <summary>Whether this fixed adapter is implemented on the selected platform.</summary>
		bool IsAvailable(string adapterId, string platform);
		/// <summary>Whether this adapter implements source-specific updates on the selected platform.</summary>
		bool SupportsUpdates(string adapterId, string platform) => false;
		/// <summary>Reads package and usable-launcher evidence without installation.</summary>
		Task<ExternalToolObservation> ObserveAsync(ToolOwnedToolDescriptor descriptor, CancellationToken cancellationToken);
		/// <summary>Checks a reviewed update source during the existing catalog refresh without changing the installation.</summary>
		Task<ExternalToolObservation> CheckForUpdatesAsync(ToolOwnedToolDescriptor descriptor, ExternalToolObservation observation, CancellationToken cancellationToken)
			=> Task.FromResult(observation);
		/// <summary>Resolves an immutable concrete plan for user confirmation.</summary>
		Task<ExternalHostInstallPlan> PrepareAsync(ToolOwnedToolDescriptor descriptor, string snapshotKey, CancellationToken cancellationToken);
		/// <summary>Prepares an update of the selected installed identity through its existing source.</summary>
		Task<ExternalHostInstallPlan> PrepareUpdateAsync(ToolOwnedToolDescriptor descriptor, string snapshotKey, CancellationToken cancellationToken)
			=> throw new ExternalHostInstallRefusedException("This adapter does not provide a reviewed update route.");
		/// <summary>Prepares from installation and release evidence freshly collected by this owner operation.</summary>
		Task<ExternalHostInstallPlan> PrepareUpdateAsync(ToolOwnedToolDescriptor descriptor, string snapshotKey, ExternalToolObservation observation, CancellationToken cancellationToken)
			=> PrepareUpdateAsync(descriptor, snapshotKey, cancellationToken);
		/// <summary>Resolves an explicitly selected fixed route without falling back when prerequisites are missing.</summary>
		Task<ExternalHostInstallPlan> PrepareAsync(ToolOwnedToolDescriptor descriptor, string snapshotKey, string routeId, CancellationToken cancellationToken)
			=> routeId == "default" ? PrepareAsync(descriptor, snapshotKey, cancellationToken) : throw new ExternalHostInstallRefusedException("This adapter has no such reviewed route.");
		/// <summary>Reserves a related owner before the catalog installer gate where required.</summary>
		Task<IAsyncDisposable?> AcquireMutationLeaseAsync(ExternalHostInstallPlan plan, CancellationToken cancellationToken);
		/// <summary>Checks the exact confirmed prerequisites immediately before mutation.</summary>
		Task RevalidateAsync(ExternalHostInstallPlan plan, CancellationToken cancellationToken);
		/// <summary>Executes through the catalog's retained process handle, or performs the confirmed atomic placement.</summary>
		Task<ExternalHostInstallExecutionResult> ExecuteAsync(ExternalHostInstallPlan plan,
			Func<CapturedLaunch, CancellationToken, Task<int>> runInstaller, Action mutationStarted, CancellationToken cancellationToken);
		/// <summary>Requires fresh evidence for the exact selected package or destination.</summary>
		bool IsResultObserved(ExternalHostInstallPlan plan, ExternalToolObservation observation) => observation.Presence == ExternalToolPresence.Present;
	}
}
