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
		bool IsStale = false);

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

		/// <summary>A known owner mutation, including a process whose visible wait was canceled.</summary>
		public bool IsBusy => IsProcessRunning || Operation?.Status is ExternalToolOperationStatus.Preparing
			or ExternalToolOperationStatus.Running or ExternalToolOperationStatus.AwaitingObservation;
	}
}
