// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	/// <summary>An explicitly requested action delegated to the application owner.</summary>
	public enum ExternalToolOperationKind
	{
		/// <summary>Open or run the owner's setup entry point.</summary>
		Install,
		/// <summary>Run the owner's removal command after confirmation.</summary>
		Remove,
	}

	/// <summary>Handoff progress, independent of installation evidence.</summary>
	public enum ExternalToolOperationStatus
	{
		/// <summary>Checking and persisting the explicit request before handoff.</summary>
		Preparing,
		/// <summary>The owner process is known to be running.</summary>
		Running,
		/// <summary>A setup page was opened. Installation is unconfirmed.</summary>
		HandoffOpened,
		/// <summary>The process exited and installation evidence is being refreshed.</summary>
		AwaitingObservation,
		/// <summary>The requested installation or absence was observed.</summary>
		Completed,
		/// <summary>The request or owner process failed.</summary>
		Failed,
		/// <summary>The owner may still be working. No automatic retry is permitted.</summary>
		Unknown,
	}

	/// <summary>Durable intent and outcome. A process identifier is deliberately not persisted.</summary>
	public sealed record ExternalToolOperation(
		Guid Id,
		ExternalToolOperationKind Kind,
		string Revision,
		DateTimeOffset RequestedAt,
		ExternalToolOperationStatus Status,
		string Message);
}
