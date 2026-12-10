// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Linq;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// UnrealGameSyncShared keeps its own FileFilter (the sync stage resolves the UnrealGameSync one, not EpicGames.Core's), so the literal fast-path is covered here too.
	/// </summary>
	public class FileFilterTests
	{
		[Fact]
		public void LastMatchingRuleWins()
		{
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(["-/Game/Plugins/...", "/Game/Plugins/Kept/..."]);
			Assert.False(filter.Matches("Game/Plugins/Other/File.uasset"));
			Assert.True(filter.Matches("Game/Plugins/Kept/File.uasset"));
			Assert.True(filter.Matches("Game/Content/File.uasset"));
		}

		[Fact]
		public void LiteralMatchingIsCaseInsensitive()
		{
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(["-/Game/Plugins/Excluded/..."]);
			Assert.False(filter.Matches("game/plugins/EXCLUDED/File.uasset"));
			Assert.True(filter.Matches("game/plugins/Excluded2/File.uasset"));
		}

		[Fact]
		public void ManyLiteralSiblingRules()
		{
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(Enumerable.Range(0, 4000).Select(i => $"-/Game/Plugins/Plugin{i}/Content/..."));
			Assert.False(filter.Matches("Game/Plugins/Plugin1234/Content/File.uasset"));
			Assert.True(filter.Matches("Game/Plugins/Plugin1234/Config/Default.ini"));
			Assert.True(filter.Matches("Game/Plugins/KeptPlugin/Content/File.uasset"));
		}

		[Fact]
		public void WildcardBranchesStillMatch()
		{
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(["-/Game/.../Intermediate/...", "-/Game/Plugins/Temp*/...", "-*.pdb"]);
			Assert.False(filter.Matches("Game/A/B/Intermediate/File.obj"));
			Assert.False(filter.Matches("Game/Plugins/TempThing/File.uasset"));
			Assert.False(filter.Matches("Game/Binaries/App.pdb"));
			Assert.True(filter.Matches("Game/Plugins/Kept/File.uasset"));
		}

		[Fact]
		public void CaseVariantSiblingPatternsBothApply()
		{
			// Fragments differing only by case produce distinct branches that must both keep matching.
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(["-/Game/Foo/A/...", "/Game/FOO/B/..."]);
			Assert.False(filter.Matches("Game/foo/A/File.uasset"));
			Assert.True(filter.Matches("Game/foo/B/File.uasset"));
		}

		[Fact]
		public void MatchingIsCultureInvariant()
		{
			// Under tr-TR, culture-sensitive folding treats 'I' and 'i' as different,
			// so both the dictionary lookup and the pattern scan must fold case invariantly.
			System.Globalization.CultureInfo previousCulture = System.Threading.Thread.CurrentThread.CurrentCulture;
			try
			{
				System.Threading.Thread.CurrentThread.CurrentCulture = new System.Globalization.CultureInfo("tr-TR");
				FileFilter filter = new(FileFilterType.Include);
				filter.AddRules(["-/Game/I/...", "-/Game/Items*/..."]);
				Assert.False(filter.Matches("Game/i/File.uasset"));
				Assert.False(filter.Matches("Game/items2/File.uasset"));
				Assert.True(filter.Matches("Game/Other/File.uasset"));
			}
			finally
			{
				System.Threading.Thread.CurrentThread.CurrentCulture = previousCulture;
			}
		}

		[Fact]
		public void CopyConstructorPreservesMatching()
		{
			FileFilter original = new(FileFilterType.Include);
			original.AddRules(["-/Game/Plugins/Excluded/...", "-/Game/Foo/A/...", "/Game/FOO/B/...", "-/Game/.../Intermediate/...", "-*.pdb"]);
			FileFilter copy = new(original);
			foreach (string path in new[]
			{
				"Game/Plugins/Excluded/File.uasset",
				"Game/plugins/excluded/File.uasset",
				"Game/foo/A/File.uasset",
				"Game/foo/B/File.uasset",
				"Game/X/Intermediate/File.obj",
				"Game/Binaries/App.pdb",
				"Game/Kept/File.uasset",
			})
			{
				Assert.True(original.Matches(path) == copy.Matches(path), path);
			}
		}

		[Fact]
		public void TrailingDotMatchesExtensionlessNames()
		{
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(["-/Game/Raw/*."]);
			Assert.False(filter.Matches("Game/Raw/LICENSE"));
			Assert.True(filter.Matches("Game/Raw/readme.txt"));
		}
	}
}
