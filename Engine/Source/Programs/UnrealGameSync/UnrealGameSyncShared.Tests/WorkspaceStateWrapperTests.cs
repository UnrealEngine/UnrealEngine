// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using EpicGames.Core;
using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// The state of a workspace, as more than one process reads and writes it
/// </summary>
public sealed class WorkspaceStateWrapperTests : IDisposable
{
	/// <summary>
	/// The root of the workspace of a test
	/// </summary>
	readonly DirectoryReference _rootDir = new DirectoryReference(Path.Join(Path.GetTempPath(), $"WorkspaceStateWrapperTests-{Guid.NewGuid():N}"));

	/// <inheritdoc/>
	public void Dispose()
	{
		if (DirectoryReference.Exists(_rootDir))
		{
			DirectoryReference.Delete(_rootDir, true);
		}
	}

	/// <summary>
	/// A refresh picks up a change another instance wrote to the file, without relying on the watcher of the file
	/// </summary>
	[Fact]
	public void RefreshReadsAChangeFromAnotherInstance()
	{
		using WorkspaceStateWrapper reader = new WorkspaceStateWrapper(_rootDir, () => new WorkspaceState());
		using (WorkspaceStateWrapper writer = new WorkspaceStateWrapper(_rootDir, () => new WorkspaceState()))
		{
			writer.Modify(state => state.CurrentChangeNumber = 123);
		}

		reader.Refresh();

		Assert.Equal(123, reader.Current.CurrentChangeNumber);
	}

	/// <summary>
	/// A refresh of a file nobody changed tells the listeners nothing
	/// </summary>
	[Fact]
	public void RefreshOfAnUnchangedFileDoesNotNotify()
	{
		using (WorkspaceStateWrapper writer = new WorkspaceStateWrapper(_rootDir, () => new WorkspaceState()))
		{
			writer.Modify(state => state.CurrentChangeNumber = 123);
		}

		using WorkspaceStateWrapper reader = new WorkspaceStateWrapper(_rootDir, () => new WorkspaceState());
		int notifications = 0;
		reader.OnModified += _ => notifications++;

		reader.Refresh();

		Assert.Equal(0, notifications);
		Assert.Equal(123, reader.Current.CurrentChangeNumber);
	}
}
