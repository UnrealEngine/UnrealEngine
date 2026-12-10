// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealGameSync;

/// <summary>
/// What finishing a sync that left files to resolve records, for a sync that had nothing else left to do: once the files are
/// resolved, the workspace is marked as synced without syncing again
/// </summary>
/// <param name="ChangeNumber">The changelist the sync took the workspace to</param>
/// <param name="CodeChangeNumber">The last code changelist at or before it</param>
/// <param name="PreviousChangeNumber">The changelist the workspace was synced to before, for the history of its syncs</param>
/// <param name="StoppedAtChangeNumber">The current changelist of the workspace when the sync stopped; a workspace that has another
/// since has changed, and isn't marked</param>
/// <param name="SingleChange">Whether the sync took a single change only, which is recorded as an additional change</param>
/// <param name="StreamName">The stream the sync was of, or null for a workspace without one</param>
public sealed record PendingSyncCompletion(int ChangeNumber, int CodeChangeNumber, int PreviousChangeNumber, int StoppedAtChangeNumber, bool SingleChange, string? StreamName);
