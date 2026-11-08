// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	/// <summary>Non-executing evidence about an owner-managed application.</summary>
	public enum ExternalToolPresence
	{
		/// <summary>The installation could not be checked.</summary>
		Unknown,
		/// <summary>The declared executable was found.</summary>
		Present,
		/// <summary>A successful check found no declared executable.</summary>
		Absent,
	}

	/// <summary>Installation evidence. Presence does not establish feature readiness or file ownership.</summary>
	public sealed record ExternalToolObservation(
		ExternalToolPresence Presence = ExternalToolPresence.Unknown,
		string? ExecutablePath = null,
		string? Version = null,
		DateTimeOffset? LastSuccessfulObservation = null,
		string? Error = null,
		ExternalToolPresence LastConfirmedPresence = ExternalToolPresence.Unknown,
		bool IsStale = false)
	{
		/// <summary>The application's own version, separate from the source version used to compare update artifacts.</summary>
		public string? ApplicationVersion { get; init; }
		/// <summary>The selected installation uses a registered Windows package version for updates.</summary>
		[System.Text.Json.Serialization.JsonIgnore]
		public bool UsesPackageVersion => Installations.FirstOrDefault(installation => installation.Id == SelectedInstallationId)?.UsesPackageVersion == true;
		/// <summary>The application version shown to users. Missing application metadata does not become a package version.</summary>
		[System.Text.Json.Serialization.JsonIgnore]
		public string? DisplayVersion => ApplicationVersion ?? (UsesPackageVersion ? null : Version);
		/// <summary>All independently detected installations, including unusable or conflicting candidates.</summary>
		public IReadOnlyList<ExternalHostInstallation> Installations { get; init; } = Array.Empty<ExternalHostInstallation>();
		/// <summary>The selected usable launcher identity, when one was established.</summary>
		public string? SelectedInstallationId { get; init; }
		/// <summary>The latest stable application version from its reviewed update source.</summary>
		public string? LatestVersion { get; init; }
		/// <summary>An exact package manager reports an offered update without a comparable release version.</summary>
		public bool? OwnerUpdateAvailable { get; init; }
		/// <summary>Time of the last successful release check, independent of installation observation.</summary>
		public DateTimeOffset? LastSuccessfulUpdateCheck { get; init; }
		/// <summary>A release-check failure does not invalidate local installation evidence.</summary>
		public string? UpdateError { get; init; }
		/// <summary>Fresh installation and release evidence establish a newer stable version.</summary>
		public bool HasUpdate => Presence == ExternalToolPresence.Present && !IsStale && UpdateError == null
			&& (OwnerUpdateAvailable == true || IsNewerVersion(Version, LatestVersion));

		static bool IsNewerVersion(string? installedVersion, string? latestVersion)
		{
			if (!System.Version.TryParse(installedVersion, out System.Version? installed)
				|| !System.Version.TryParse(latestVersion, out System.Version? latest))
			{
				return false;
			}
			return new System.Version(latest.Major, latest.Minor, Math.Max(0, latest.Build), Math.Max(0, latest.Revision))
				> new System.Version(installed.Major, installed.Minor, Math.Max(0, installed.Build), Math.Max(0, installed.Revision));
		}
	}

	/// <summary>Source-bound presentation of a tool-owned installation, separate from managed deployments.</summary>
	public sealed record ToolOwnedToolInfo(
		string OwnerName,
		string Revision,
		ExternalToolObservation Observation,
		bool SourceAvailable,
		string? ManagementUrl,
		ExternalToolOperation? Operation = null,
		bool IsProcessRunning = false,
		bool CanInstall = false,
		bool CanRemove = false,
		string? SnapshotKey = null,
		bool CanLaunch = false,
		string? SourceName = null)
	{
		/// <summary>The setup action opens the owner's page instead of starting an installer process.</summary>
		public bool OpensSetupPage { get; init; }

		/// <summary>Setup requires preparing and confirming a fixed host-install plan.</summary>
		public bool RequiresInstallPlan { get; init; }

		/// <summary>A fixed adapter provides a reviewed update route.</summary>
		public bool SupportsUpdate { get; init; }

		/// <summary>Fresh update evidence and the current lifecycle allow preparing an update.</summary>
		public bool CanUpdate { get; init; }

		/// <summary>A known owner mutation, including a process whose visible wait was canceled.</summary>
		public bool IsBusy => IsProcessRunning || Operation?.Status is ExternalToolOperationStatus.Preparing
			or ExternalToolOperationStatus.Running or ExternalToolOperationStatus.AwaitingObservation;
	}
}
