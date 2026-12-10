// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// The sync filter hash is persisted in workspace state and compared across UGS versions, so its format is pinned here.
	/// The reconcile decision that consumes it is table-tested
	/// because "Apply Sync Filter Now" depends on it returning quickly when nothing changed.
	/// </summary>
	public class SyncFilterReconcileTests
	{
		[Fact]
		public void FilterHashFormatIsStable()
		{
			string[] paths = { "/Engine/...", "/FortniteGame/..." };
			string[] filter = { "-/Engine/Platforms/...", "+/Engine/Platforms/Win64/..." };
			// SHA1 of "<path>\n" per path, then "--FROM--\n" and the filter lines joined by "\n" (only when a filter exists).
			Assert.Equal("20550516fafaf7021dbb5f6e50f490df6f7a18d4", WorkspaceUpdate.ComputeSyncFilterHash(paths, filter));
			Assert.Equal("b6d4eaacc53b239da6a91b008d97501a1e680ee0", WorkspaceUpdate.ComputeSyncFilterHash(paths, System.Array.Empty<string>()));
		}

		[Fact]
		public void FilterHashDependsOnOrder()
		{
			string[] filter = { "-/A/...", "-/B/..." };
			string[] reversed = { "-/B/...", "-/A/..." };
			Assert.NotEqual(WorkspaceUpdate.ComputeSyncFilterHash(new[] { "/..." }, filter), WorkspaceUpdate.ComputeSyncFilterHash(new[] { "/..." }, reversed));
		}

		[Theory]
		[InlineData(null, "abc", false, true)]      // first sync of a workspace without a stored hash: reconcile
		[InlineData("", "abc", false, true)]        // same, empty string form
		[InlineData("INVALID", "abc", false, true)] // interrupted reconcile: always finish it
		[InlineData("abc", "abc", false, false)]    // unchanged filter, regular sync: nothing to remove
		[InlineData("abc", "def", false, true)]     // filter changed: reconcile
		[InlineData("abc", "abc", true, false)]     // Apply Sync Filter Now with nothing changed: do not enumerate the workspace
		[InlineData("abc", "def", true, true)]      // Apply Sync Filter Now after a filter change: reconcile
		[InlineData("INVALID", "abc", true, true)]  // Apply Sync Filter Now after an interrupted reconcile: forced
		[InlineData(null, "abc", true, true)]       // Apply Sync Filter Now on a workspace that never stored a hash: forced
		public void ReconcileOnlyWhenTheFilterChangedOrTheLastReconcileDidNotComplete(string? stored, string next, bool refilter, bool expected)
		{
			Assert.Equal(expected, WorkspaceUpdate.ShouldReconcileSyncFilter(stored, next, refilter));
		}
	}
}
