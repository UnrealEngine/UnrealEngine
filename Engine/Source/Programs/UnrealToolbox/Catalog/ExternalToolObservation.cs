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
		string? ManagementUrl);
}
