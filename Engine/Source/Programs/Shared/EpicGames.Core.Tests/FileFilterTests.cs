// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Linq;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests
{
	[TestClass]
	public class FileFilterTests
	{
		[TestMethod]
		public void LastMatchingRuleWins()
		{
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(["-/Game/Plugins/...", "/Game/Plugins/Kept/..."]);
			Assert.IsFalse(filter.Matches("Game/Plugins/Other/File.uasset"));
			Assert.IsTrue(filter.Matches("Game/Plugins/Kept/File.uasset"));
			Assert.IsTrue(filter.Matches("Game/Content/File.uasset"));
		}

		[TestMethod]
		public void LiteralMatchingIsCaseInsensitive()
		{
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(["-/Game/Plugins/Excluded/..."]);
			Assert.IsFalse(filter.Matches("game/plugins/EXCLUDED/File.uasset"));
			Assert.IsTrue(filter.Matches("game/plugins/Excluded2/File.uasset"));
		}

		[TestMethod]
		public void ManyLiteralSiblingRules()
		{
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(Enumerable.Range(0, 4000).Select(i => $"-/Game/Plugins/Plugin{i}/Content/..."));
			Assert.IsFalse(filter.Matches("Game/Plugins/Plugin1234/Content/File.uasset"));
			Assert.IsTrue(filter.Matches("Game/Plugins/Plugin1234/Config/Default.ini"));
			Assert.IsTrue(filter.Matches("Game/Plugins/KeptPlugin/Content/File.uasset"));
		}

		[TestMethod]
		public void WildcardBranchesStillMatch()
		{
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(["-/Game/.../Intermediate/...", "-/Game/Plugins/Temp*/...", "-*.pdb"]);
			Assert.IsFalse(filter.Matches("Game/A/B/Intermediate/File.obj"));
			Assert.IsFalse(filter.Matches("Game/Plugins/TempThing/File.uasset"));
			Assert.IsFalse(filter.Matches("Game/Binaries/App.pdb"));
			Assert.IsTrue(filter.Matches("Game/Plugins/Kept/File.uasset"));
		}

		[TestMethod]
		public void CaseVariantSiblingPatternsBothApply()
		{
			// Fragments differing only by case produce distinct branches that must both keep matching.
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(["-/Game/Foo/A/...", "/Game/FOO/B/..."]);
			Assert.IsFalse(filter.Matches("Game/foo/A/File.uasset"));
			Assert.IsTrue(filter.Matches("Game/foo/B/File.uasset"));
		}

		[TestMethod]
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
				Assert.IsFalse(filter.Matches("Game/i/File.uasset"));
				Assert.IsFalse(filter.Matches("Game/items2/File.uasset"));
				Assert.IsTrue(filter.Matches("Game/Other/File.uasset"));
			}
			finally
			{
				System.Threading.Thread.CurrentThread.CurrentCulture = previousCulture;
			}
		}

		[TestMethod]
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
				Assert.AreEqual(original.Matches(path), copy.Matches(path), path);
			}
		}

		[TestMethod]
		public void TrailingDotMatchesExtensionlessNames()
		{
			FileFilter filter = new(FileFilterType.Include);
			filter.AddRules(["-/Game/Raw/*."]);
			Assert.IsFalse(filter.Matches("Game/Raw/LICENSE"));
			Assert.IsTrue(filter.Matches("Game/Raw/readme.txt"));
		}
	}
}
