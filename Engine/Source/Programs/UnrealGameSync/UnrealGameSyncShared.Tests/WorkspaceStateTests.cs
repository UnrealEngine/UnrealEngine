// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using EpicGames.Core;
using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// Finishing a sync that stopped because files needed resolving, once they are resolved
/// </summary>
public sealed class WorkspaceStateTests : IDisposable
{
	/// <summary>
	/// The root of the workspace of a test
	/// </summary>
	readonly DirectoryReference _rootDir = new DirectoryReference(Path.Join(Path.GetTempPath(), $"WorkspaceStateTests-{Guid.NewGuid():N}"));

	/// <inheritdoc/>
	public void Dispose()
	{
		if (DirectoryReference.Exists(_rootDir))
		{
			DirectoryReference.Delete(_rootDir, true);
		}
	}

	/// <summary>
	/// The stream of the workspace of a test
	/// </summary>
	const string Stream = "//Test/Main";

	/// <summary>
	/// Creates the state of a workspace synced to 100 whose sync to 200 stopped on files to resolve
	/// </summary>
	/// <param name="completion">What finishing the sync records, or null for a sync that had more left to do</param>
	/// <returns>The state</returns>
	static WorkspaceState CreateStoppedOnResolve(PendingSyncCompletion? completion) => new WorkspaceState
	{
		StreamName = Stream,
		CurrentChangeNumber = 100,
		CurrentCodeChangeNumber = 90,
		LastSyncChangeNumber = 200,
		LastSyncResult = WorkspaceUpdateResult.FilesToResolve,
		LastSyncResultMessage = "Files need resolving.",
		PendingSyncCompletion = completion,
	};

	/// <summary>
	/// The workspace takes the changelists of the sync, and the sync becomes a successful one
	/// </summary>
	[Fact]
	public void CompletingASyncRecordsItsChangelists()
	{
		WorkspaceState state = CreateStoppedOnResolve(new PendingSyncCompletion(200, 190, 100, 100, false, Stream));

		PendingSyncCompletion? completion = state.CompleteSyncAfterResolve();

		Assert.NotNull(completion);
		Assert.Equal(200, state.CurrentChangeNumber);
		Assert.Equal(190, state.CurrentCodeChangeNumber);
		Assert.Equal(WorkspaceUpdateResult.Success, state.LastSyncResult);
		Assert.Equal("Update succeeded", state.LastSyncResultMessage);
		Assert.Null(state.PendingSyncCompletion);
	}

	/// <summary>
	/// A sync that cleared the current changelist itself before it stopped, as the cache of a Perforce sync does, is still completed
	/// </summary>
	[Fact]
	public void ASyncThatClearedTheCurrentChangeIsCompleted()
	{
		WorkspaceState state = CreateStoppedOnResolve(new PendingSyncCompletion(200, 190, 100, -1, false, Stream));
		state.CurrentChangeNumber = -1;

		Assert.NotNull(state.CompleteSyncAfterResolve());

		Assert.Equal(200, state.CurrentChangeNumber);
	}

	/// <summary>
	/// A single change is recorded as an additional change, as a sync of it does
	/// </summary>
	[Fact]
	public void CompletingASingleChangeAddsIt()
	{
		WorkspaceState state = CreateStoppedOnResolve(new PendingSyncCompletion(200, 190, 100, 100, true, Stream));

		Assert.NotNull(state.CompleteSyncAfterResolve());

		Assert.Equal(100, state.CurrentChangeNumber);
		Assert.Equal([200], state.AdditionalChangeNumbers);
	}

	/// <summary>
	/// A sync that had more left to do, such as post-sync steps, saved nothing to record and is left to sync again
	/// </summary>
	[Fact]
	public void ASyncWithMoreToDoIsNotCompleted()
	{
		WorkspaceState state = CreateStoppedOnResolve(null);

		Assert.Null(state.CompleteSyncAfterResolve());

		Assert.Equal(100, state.CurrentChangeNumber);
		Assert.Equal(WorkspaceUpdateResult.FilesToResolve, state.LastSyncResult);
	}

	/// <summary>
	/// What an earlier sync saved isn't applied to a later sync's result
	/// </summary>
	[Theory]
	[InlineData(WorkspaceUpdateResult.FilesToResolve, 300)]
	[InlineData(WorkspaceUpdateResult.FailedToSync, 200)]
	public void WhatAnotherSyncSavedIsNotApplied(WorkspaceUpdateResult lastSyncResult, int lastSyncChangeNumber)
	{
		WorkspaceState state = CreateStoppedOnResolve(new PendingSyncCompletion(200, 190, 100, 100, false, Stream));
		state.LastSyncResult = lastSyncResult;
		state.LastSyncChangeNumber = lastSyncChangeNumber;

		Assert.Null(state.CompleteSyncAfterResolve());

		Assert.Equal(100, state.CurrentChangeNumber);
		Assert.Equal(lastSyncResult, state.LastSyncResult);
	}

	/// <summary>
	/// A workspace that moved since the sync, to another stream or to another changelist (a sync that started since), isn't
	/// marked with the changelist of the earlier sync
	/// </summary>
	[Theory]
	[InlineData("//Test/Other", 100)]
	[InlineData(Stream, -1)]
	public void AWorkspaceThatMovedIsNotCompleted(string streamName, int currentChangeNumber)
	{
		WorkspaceState state = CreateStoppedOnResolve(new PendingSyncCompletion(200, 190, 100, 100, false, Stream));
		state.StreamName = streamName;
		state.CurrentChangeNumber = currentChangeNumber;

		Assert.Null(state.CompleteSyncAfterResolve());

		Assert.Equal(currentChangeNumber, state.CurrentChangeNumber);
		Assert.Equal(WorkspaceUpdateResult.FilesToResolve, state.LastSyncResult);
	}

	/// <summary>
	/// What to record is kept in the file of the state, so that the tab that finishes the sync needn't be the process that ran it
	/// </summary>
	[Fact]
	public void WhatToRecordIsSavedWithTheState()
	{
		PendingSyncCompletion completion = new PendingSyncCompletion(200, 190, 100, 100, false, Stream);
		using (WorkspaceStateWrapper writer = new WorkspaceStateWrapper(_rootDir, () => new WorkspaceState()))
		{
			writer.Modify(x => x.CopyFrom(CreateStoppedOnResolve(completion)));
		}

		using WorkspaceStateWrapper reader = new WorkspaceStateWrapper(_rootDir, () => new WorkspaceState());

		Assert.Equal(completion, reader.Current.PendingSyncCompletion);
	}
}
