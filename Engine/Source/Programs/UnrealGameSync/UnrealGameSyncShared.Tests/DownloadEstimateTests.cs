// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// The on-request download estimate must count exactly what the sync stage would transfer:
	/// preview records that pass the sync filter and are not deletions.
	/// </summary>
	public class DownloadEstimateTests
	{
		static readonly string[] s_syncFilter =
		{
			"; comment lines and blanks are ignored",
			"",
			"-/Engine/Platforms/...",
			"/Engine/Platforms/Win64/...",
			"-/FortniteGame/Plugins/GameFeatures/Juno/...",
		};

		[Fact]
		public void FilterIgnoresCommentsAndBlanks()
		{
			FileFilter filter = WorkspaceUpdate.CreateSyncFileFilter(s_syncFilter);
			Assert.True(filter.Matches("/Engine/Source/Runtime/Core/Core.cpp"));
			Assert.False(filter.Matches("/Engine/Platforms/PS5/Source/x.cpp"));
			Assert.True(filter.Matches("/Engine/Platforms/Win64/Source/x.cpp"));
			Assert.False(filter.Matches("/FortniteGame/Plugins/GameFeatures/Juno/JunoRoot/Content/a.uasset"));
		}

		[Fact]
		public void CountsOnlyRecordsTheSyncWouldFetch()
		{
			FileFilter filter = WorkspaceUpdate.CreateSyncFileFilter(s_syncFilter);
			Assert.True(WorkspaceUpdate.CountsTowardDownload("/Engine/Source/Runtime/Core/Core.cpp", deleted: false, filter));
			Assert.True(WorkspaceUpdate.CountsTowardDownload("/Engine/Platforms/Win64/Source/x.cpp", deleted: false, filter)); // re-included platform
			Assert.False(WorkspaceUpdate.CountsTowardDownload("/Engine/Platforms/PS5/Source/x.cpp", deleted: false, filter)); // excluded by the filter
			Assert.False(WorkspaceUpdate.CountsTowardDownload("/FortniteGame/Plugins/GameFeatures/Juno/JunoRoot/Content/a.uasset", deleted: false, filter));
			Assert.False(WorkspaceUpdate.CountsTowardDownload("/FortniteGame/Content/Maps/m.umap", deleted: true, filter)); // deletion: nothing to download
		}

		[Fact]
		public void EmptyFilterFetchesEverythingExceptDeletions()
		{
			FileFilter filter = WorkspaceUpdate.CreateSyncFileFilter(new string[0]);
			Assert.True(WorkspaceUpdate.CountsTowardDownload("/a", deleted: false, filter));
			Assert.False(WorkspaceUpdate.CountsTowardDownload("/b", deleted: true, filter));
		}
	}
}
