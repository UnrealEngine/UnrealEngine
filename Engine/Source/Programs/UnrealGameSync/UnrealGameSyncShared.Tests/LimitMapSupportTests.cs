// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Xunit;

namespace UnrealGameSync.Tests;

public sealed class LimitMapSupportTests
{
	[Theory]
	[InlineData("//depot/Main/Docs/...", true)]
	[InlineData("//depot/Main/Docs/Readme.txt", true)]
	[InlineData("//depot/Main/.../*.uasset", false)]
	[InlineData("//depot/Main/Third/.../Android/...", false)]
	[InlineData("//depot/Main/Docs/*.txt", false)]
	public void OnlySimplePathsAreUsedToProbeTheServer(string path, bool expected)
	{
		Assert.Equal(expected, LimitMapSupport.IsCheapProbe(path));
	}

	[Fact]
	public void AnExclusionThatALaterIncludePartlyUndoesIsNotUsedToCheckTheMap()
	{
		// Files under Docs/Keep come back with the map, which would look like the Docs exclusion failing
		string[] entries = ["//...", "-//depot/Main/Docs/...", "//depot/Main/Docs/Keep/...", "-//depot/Main/Other/...", "//depot/Main/.../*.txt", "-//depot/Main/Last/..."];

		Assert.True(LimitMapSupport.IsPartlyRestored(entries, 1));
		Assert.True(LimitMapSupport.IsPartlyRestored(entries, 3)); // a later mask could match anywhere
		Assert.False(LimitMapSupport.IsPartlyRestored(entries, 5));

		// A later include of a folder that contains the exclusion brings all of it back
		string[] parent = ["//...", "-//depot/Main/Docs/Temp/...", "//depot/Main/Docs/...", "-//depot/Main/Other/..."];
		Assert.True(LimitMapSupport.IsPartlyRestored(parent, 1));
		Assert.False(LimitMapSupport.IsPartlyRestored(parent, 3));
	}

	[Theory]
	[InlineData("//depot/Main/.p4ignore.txt", true)]
	[InlineData("//depot/Main/Engine/Build/Build.version", true)]
	[InlineData("//depot/Main/Docs/Read me.txt", true)]
	[InlineData("//depot/Main/Docs/Trailing space ", false)]
	[InlineData("//depot/Main/Docs/Quote\"d.txt", false)]
	[InlineData("//depot/Main/Docs/Name%40Home.txt", false)]
	[InlineData("//depot/Main/Docs/Tab\tName.txt", false)]
	[InlineData("//depot/Main/Docs/Back\\slash\\", false)]
	[InlineData("//depot/Main/Docs/...", false)]
	[InlineData("Docs/Readme.txt", false)]
	public void OnlyPlainFileNamesAreUsedToCheckTheServerAppliesLimitMaps(string depotFile, bool expected)
	{
		// Spaces are taken literally; control characters make an entry silently match nothing, escaped characters and wildcards change what it names
		Assert.Equal(expected, LimitMapSupport.IsSafeProbeFile(depotFile));
	}
}
