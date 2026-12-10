// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using EpicGames.Core;
using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// The changes a workspace was synced to, which the build list marks
/// </summary>
public sealed class WorkspaceSyncHistoryTests : IDisposable
{
	/// <summary>
	/// The root of the workspace of a test
	/// </summary>
	readonly DirectoryReference _rootDir = new DirectoryReference(Path.Join(Path.GetTempPath(), $"WorkspaceSyncHistoryTests-{Guid.NewGuid():N}"));

	/// <inheritdoc/>
	public void Dispose()
	{
		if (DirectoryReference.Exists(_rootDir))
		{
			DirectoryReference.Delete(_rootDir, true);
		}
	}

	/// <summary>
	/// Changes added to the history are read back, oldest first, without changes that aren't positive or twice
	/// </summary>
	[Fact]
	public void AddsAndLoadsChanges()
	{
		DirectoryReference.CreateDirectory(UserSettings.GetConfigDir(_rootDir));

		Assert.Equal([100, 200], WorkspaceSyncHistory.Add(_rootDir, [200, -1, 100]));
		Assert.Equal([100, 200, 300], WorkspaceSyncHistory.Add(_rootDir, [300, 200]));
		Assert.Equal([100, 200, 300], WorkspaceSyncHistory.Load(_rootDir).Order());
	}

	/// <summary>
	/// A file that isn't a history, such as the JSON value null, reads as an empty history and is written again
	/// </summary>
	[Fact]
	public void ReadsAFileThatIsNotAHistoryAsEmpty()
	{
		DirectoryReference.CreateDirectory(UserSettings.GetConfigDir(_rootDir));
		FileReference.WriteAllText(WorkspaceSyncHistory.GetFile(_rootDir), "null");

		Assert.Empty(WorkspaceSyncHistory.Load(_rootDir));
		Assert.Equal([100], WorkspaceSyncHistory.Add(_rootDir, [100]));
		Assert.Equal([100], WorkspaceSyncHistory.Load(_rootDir).Order());
	}

	/// <summary>
	/// A history over the limit is cut down when it's written, even when the change added is in it already
	/// </summary>
	[Fact]
	public void WritesTheLimitBackWhenNothingIsAdded()
	{
		DirectoryReference.CreateDirectory(UserSettings.GetConfigDir(_rootDir));
		string changes = String.Join(",", Enumerable.Range(1, WorkspaceSyncHistory.MaxChanges + 5));
		FileReference.WriteAllText(WorkspaceSyncHistory.GetFile(_rootDir), $"{{\"Changes\":[{changes}]}}");

		Assert.Equal(WorkspaceSyncHistory.MaxChanges, WorkspaceSyncHistory.Add(_rootDir, [10]).Count);
		using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllText(WorkspaceSyncHistory.GetFile(_rootDir)));
		JsonElement written = document.RootElement.EnumerateObject().Single().Value;
		Assert.Equal(WorkspaceSyncHistory.MaxChanges, written.GetArrayLength());
		Assert.Equal(6, written[0].GetInt32());
	}

	/// <summary>
	/// The history keeps the newest changes
	/// </summary>
	[Fact]
	public void KeepsTheNewestChanges()
	{
		DirectoryReference.CreateDirectory(UserSettings.GetConfigDir(_rootDir));

		int[] changes = new int[1005];
		for (int idx = 0; idx < changes.Length; idx++)
		{
			changes[idx] = idx + 1;
		}

		List<int> history = WorkspaceSyncHistory.Add(_rootDir, changes);
		Assert.Equal(1000, history.Count);
		Assert.Equal(6, history[0]);
		Assert.Equal(1005, history[^1]);
	}

	/// <summary>
	/// Adding to the history doesn't create the .ugs folder, which would keep p4x from mounting a virtual workspace that went
	/// offline on its folder
	/// </summary>
	[Fact]
	public void DoesNotCreateTheConfigFolder()
	{
		Assert.Equal([100], WorkspaceSyncHistory.Add(_rootDir, [100]));
		Assert.False(DirectoryReference.Exists(_rootDir));
		Assert.Empty(WorkspaceSyncHistory.Load(_rootDir));
	}
}
