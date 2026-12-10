// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Perforce.Tests;

[TestClass]
public class PerforceViewMapTests
{
	[TestMethod]
	public void Mappings()
	{
		// ... wildcard with file extension (four dots)
		AssertMapSpec("//UE5/Main/Engine/Plugins/....xml Engine/Plugins/....xml")
			.Maps("//UE5/Main/Engine/Plugins/SomeFile.xml", "Engine/Plugins/SomeFile.xml")
			.Maps("//UE5/Main/Engine/Plugins/Sub/Dir/SomeFile.xml", "Engine/Plugins/Sub/Dir/SomeFile.xml")
			.NoMap("//UE5/Main/Engine/Plugins/SomeFile.cpp");

		// ... wildcard
		AssertMapSpec("//UE5/Engine/... Engine/...")
			.Maps("//UE5/Engine/SomeFile.xml", "Engine/SomeFile.xml")
			.Maps("//UE5/Engine/Some/Dir/SomeFile.xml", "Engine/Some/Dir/SomeFile.xml");

		// ... wildcard rewrite
		AssertMapSpec("//UE5/Engine/... NewDir/...")
			.Maps("//UE5/Engine/SomeFile.xml", "NewDir/SomeFile.xml")
			.Maps("//UE5/Engine/Some/Dir/SomeFile.xml", "NewDir/Some/Dir/SomeFile.xml");

		// * wildcard
		AssertMapSpec("//UE5/Engine/* Engine/*")
			.Maps("//UE5/Engine/SomeFile.xml", "Engine/SomeFile.xml")
			.NoMap("//UE5/Engine/Some/Dir/SomeFile.xml");

		// * wildcard with file extension
		AssertMapSpec("//UE5/Engine/*.cpp Engine/*.cpp")
			.Maps("//UE5/Engine/SomeFile.cpp", "Engine/SomeFile.cpp")
			.NoMap("//UE5/Engine/MyHeader.h")
			.NoMap("//UE5/Engine/Some/Dir/SomeFile.cpp");

		// %%1 numbered wildcard
		AssertMapSpec("//UE5/Engine/%%1 %%1")
			.Maps("//UE5/Engine/SomeFile.cpp", "SomeFile.cpp");
	}

	[TestMethod]
	public void QuotedPathsWithSpaces()
	{
		// Quoted paths with spaces on both sides
		AssertMapSpec("\"//UE5/Main/Foo Bar/...\" \"Engine/Foo Bar/...\"")
			.Maps("//UE5/Main/Foo Bar/SomeFile.xml", "Engine/Foo Bar/SomeFile.xml")
			.Maps("//UE5/Main/Foo Bar/Some/Dir/SomeFile.xml", "Engine/Foo Bar/Some/Dir/SomeFile.xml")
			.NoMap("//UE5/Main/FooBar/SomeFile.xml");

		// The leading '...' binds as the wildcard; everything after it (including the trailing '....xml')
		// is matched literally as the suffix.
		AssertMapSpec("\"//UE5/Main/.../FOO BAR (WINDOWS)_....xml\" \"Engine/.../FOO BAR (WINDOWS)_....xml\"")
			.Maps("//UE5/Main/Some/Dir/FOO BAR (WINDOWS)_....xml", "Engine/Some/Dir/FOO BAR (WINDOWS)_....xml")
			.NoMap("//UE5/Main/Some/Dir/SomeFile.xml");

		// Only one side quoted
		AssertMapSpec("\"//UE5/Main/Foo Bar/...\" Engine/...")
			.Maps("//UE5/Main/Foo Bar/SomeFile.xml", "Engine/SomeFile.xml");

		// Exclusion entry with quoted paths
		Assert.IsFalse(PerforceViewMapEntry.Parse("-\"//UE5/Main/Foo Bar/...\" \"Engine/Foo Bar/...\"").Include);
	}

	[TestMethod]
	public void QuotedPathsRoundTrip()
	{
		const string Mapping = "\"//UE5/Main/Foo Bar/...\" \"Engine/Foo Bar/...\"";
		Assert.AreEqual(Mapping, PerforceViewMapEntry.Parse(Mapping).ToString());

		// Paths without spaces are left unquoted
		Assert.AreEqual("//UE5/Engine/... Engine/...", PerforceViewMapEntry.Parse("//UE5/Engine/... Engine/...").ToString());
	}

	private class MapAssertion(PerforceViewMap map)
	{
		public MapAssertion Maps(string depotPath, string mappedPath)
		{
			Assert.IsTrue(map.TryMapFile(depotPath, StringComparison.Ordinal, out string target));
			Assert.AreEqual(mappedPath, target);
			return this;
		}

		public MapAssertion NoMap(string depotPath)
		{
			Assert.IsFalse(map.TryMapFile(depotPath, StringComparison.Ordinal, out string _));
			return this;
		}
	}

	private static MapAssertion AssertMapSpec(string mapping) => new(PerforceViewMap.Parse([mapping]));
}