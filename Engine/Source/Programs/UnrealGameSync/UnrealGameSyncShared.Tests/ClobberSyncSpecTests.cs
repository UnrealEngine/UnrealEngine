// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// When the server refuses to clobber a writable file, UGS force-syncs the path from the error text. That path is a raw local
	/// path, so Perforce's reserved characters (@ # * %) in it must be escaped, or an unescaped '@' (e.g. "icon_128x128@2x.png")
	/// gets parsed as a revision specifier. The file must also be synced to the batch's revision, not head.
	/// </summary>
	public class ClobberSyncSpecTests
	{
		const string AtFile = @"D:\FortniteStreamGamma\Engine\Build\Mac\Resources\Assets.xcassets\AppIcon.appiconset\icon_128x128@2x.png";

		[Fact]
		public void EscapesAtSignAndUsesBatchChange()
		{
			string[] batch = { "//ws/Engine/Build/...@61164876", "//ws/Engine/Source/Foo.cpp@61164876" };
			Assert.Equal(
				@"D:\FortniteStreamGamma\Engine\Build\Mac\Resources\Assets.xcassets\AppIcon.appiconset\icon_128x128%402x.png@61164876",
				WorkspaceUpdate.GetClobberSyncSpec(AtFile, WorkspaceUpdate.GetCommonRevisionSuffix(batch)));
		}

		[Theory]
		[InlineData(@"D:\ws\a#b.txt", @"D:\ws\a%23b.txt@5")]
		[InlineData(@"D:\ws\a*b.txt", @"D:\ws\a%2Ab.txt@5")]
		[InlineData(@"D:\ws\100%.txt", @"D:\ws\100%25.txt@5")]
		[InlineData(@"D:\ws\plain.txt", @"D:\ws\plain.txt@5")]
		public void EscapesAllPerforceWildcards(string localPath, string expected)
		{
			Assert.Equal(expected, WorkspaceUpdate.GetClobberSyncSpec(localPath, WorkspaceUpdate.GetCommonRevisionSuffix(new[] { "//ws/...@5" })));
		}

		[Fact]
		public void EscapedAtSignsInCommandsAreNotMistakenForTheRevision()
		{
			Assert.Equal("@7", WorkspaceUpdate.GetCommonRevisionSuffix(new[] { "//ws/Mac/icon%402x.png@7", "//ws/Mac/icon%403x.png@7" }));
		}

		[Fact]
		public void RemovalBatchKeepsItsRevision()
		{
			Assert.Equal("#0", WorkspaceUpdate.GetCommonRevisionSuffix(new[] { "//depot/a.txt#0", "//depot/b%40c.txt#0" }));
		}

		[Fact]
		public void MixedOrMissingRevisionsFallBackToNoSuffix()
		{
			Assert.Null(WorkspaceUpdate.GetCommonRevisionSuffix(new[] { "//ws/a.txt@1", "//ws/b.txt@2" }));
			Assert.Null(WorkspaceUpdate.GetCommonRevisionSuffix(new[] { "//ws/a.txt" }));
			Assert.Equal(@"D:\ws\a%402x.png", WorkspaceUpdate.GetClobberSyncSpec(@"D:\ws\a@2x.png", WorkspaceUpdate.GetCommonRevisionSuffix(new[] { "//ws/a.txt@1", "//ws/b.txt@2" })));
		}
	}
}
