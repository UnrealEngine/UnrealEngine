// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>An explicitly requested action delegated to the application owner.</summary>
	public enum ExternalToolOperationKind
	{
		/// <summary>Open or run the owner's setup entry point.</summary>
		Install,
		/// <summary>Run the owner's removal command after confirmation.</summary>
		Remove,
		/// <summary>Upgrade the selected application through its reviewed source.</summary>
		Update,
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
		/// <summary>The automatic update was postponed before any installer mutation.</summary>
		Deferred,
	}

	/// <summary>Durable intent and outcome. A process identifier is deliberately not persisted.</summary>
	public sealed record ExternalToolOperation(
		Guid Id,
		ExternalToolOperationKind Kind,
		string Revision,
		DateTimeOffset RequestedAt,
		ExternalToolOperationStatus Status,
		string Message)
	{
		/// <summary>The existing saved preference authorized this operation without a new prompt.</summary>
		public bool IsAutomaticUpdate { get; init; }
		/// <summary>The offered release, or installed Store version, used to avoid repeatedly retrying a failed update.</summary>
		public string? UpdateTarget { get; init; }
	}
}
