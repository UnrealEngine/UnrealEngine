// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			=> CompareVersions(latestVersion, installedVersion) > 0;

		internal static int? CompareVersions(string? firstVersion, string? secondVersion)
		{
			if (System.Version.TryParse(firstVersion, out System.Version? first) && System.Version.TryParse(secondVersion, out System.Version? second))
			{
				return new System.Version(first.Major, first.Minor, Math.Max(0, first.Build), Math.Max(0, first.Revision))
					.CompareTo(new System.Version(second.Major, second.Minor, Math.Max(0, second.Build), Math.Max(0, second.Revision)));
			}
			if (firstVersion == null || secondVersion == null || !EpicGames.Core.SemVer.TryParse(firstVersion, out _)
				|| !EpicGames.Core.SemVer.TryParse(secondVersion, out _))
			{
				return null;
			}
			string[] firstParts = firstVersion.Split('+')[0].Split('-', 2);
			string[] secondParts = secondVersion.Split('+')[0].Split('-', 2);
			int core = EpicGames.Core.SemVer.Parse(firstParts[0]).CompareTo(EpicGames.Core.SemVer.Parse(secondParts[0]));
			if (core != 0 || firstParts.Length != 2 || secondParts.Length != 2)
			{
				return core != 0 ? core : secondParts.Length - firstParts.Length;
			}
			// Hyphens belong to prerelease identifiers. Only dots separate those identifiers.
			string[] firstIdentifiers = firstParts[1].Split('.');
			string[] secondIdentifiers = secondParts[1].Split('.');
			for (int index = 0; index < Math.Min(firstIdentifiers.Length, secondIdentifiers.Length); index++)
			{
				string left = firstIdentifiers[index];
				string right = secondIdentifiers[index];
				bool leftNumeric = left.All(Char.IsAsciiDigit);
				bool rightNumeric = right.All(Char.IsAsciiDigit);
				int compared = leftNumeric && rightNumeric && left.Length != right.Length ? left.Length.CompareTo(right.Length)
					: leftNumeric != rightNumeric ? leftNumeric ? -1 : 1 : String.CompareOrdinal(left, right);
				if (compared != 0)
				{
					return compared;
				}
			}
			return firstIdentifiers.Length.CompareTo(secondIdentifiers.Length);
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

		internal ExternalToolOperation? GetAttentionOperation()
		{
			if (Operation is not ExternalToolOperation operation)
			{
				return null;
			}
			// Older builds stored this exact pre-mutation automatic deferral as Failed.
			if (operation is { Kind: ExternalToolOperationKind.Update, IsAutomaticUpdate: true, Status: ExternalToolOperationStatus.Failed, UpdateTarget: null }
				&& (operation.Message.StartsWith("Automatic update postponed. Toolbox will retry when it can confirm that ", StringComparison.Ordinal)
					&& operation.Message.EndsWith(" is closed.", StringComparison.Ordinal)
					|| operation.Message.StartsWith("Automatic update postponed. Toolbox will retry after ", StringComparison.Ordinal)
					&& operation.Message.EndsWith(" closes.", StringComparison.Ordinal)))
			{
				operation = operation with { Status = ExternalToolOperationStatus.Deferred };
			}
			if (IsBusy || !CanLaunch || operation.Status is not (ExternalToolOperationStatus.Failed or ExternalToolOperationStatus.Unknown or ExternalToolOperationStatus.Deferred)
				|| Observation is not { Presence: ExternalToolPresence.Present, IsStale: false, Error: null, LastSuccessfulObservation: DateTimeOffset observed }
				|| observed <= operation.RequestedAt)
			{
				return operation;
			}
			if (operation.Status == ExternalToolOperationStatus.Deferred)
			{
				return operation.Kind == ExternalToolOperationKind.Update && Observation.UpdateError == null
					&& Observation.LastSuccessfulUpdateCheck > operation.RequestedAt && !Observation.HasUpdate
					&& (Observation.OwnerUpdateAvailable == false || ExternalToolObservation.CompareVersions(Observation.Version, Observation.LatestVersion) >= 0)
					? null : operation;
			}
			if (operation.Kind == ExternalToolOperationKind.Install)
			{
				return RequiresInstallPlan && operation.Status == ExternalToolOperationStatus.Unknown ? null : operation;
			}
			int? compared = ExternalToolObservation.CompareVersions(Observation.Version, operation.UpdateTarget);
			return operation.Kind == ExternalToolOperationKind.Update && compared >= 0 && (Observation.OwnerUpdateAvailable != true || compared > 0)
				? null : operation;
		}
	}
}
