// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.AutomationUtils;

[TestClass]
public class ModifiedFilesTests
{
	[TestMethod]
	public void PerforceRevisionRangeOfOneChange() => Assert.AreEqual("@=123", ModifiedFiles.GetPerforceRevisionRange(new ModifiedFilesRange.AtChange(123)));

	[TestMethod]
	public void PerforceRevisionRangeOfBoundedRange() => Assert.AreEqual("@100,200", ModifiedFiles.GetPerforceRevisionRange(new ModifiedFilesRange.ChangeRange(100, 200)));

	[TestMethod]
	public void PerforceRevisionRangeOfOpenRange() => Assert.AreEqual("@>=100", ModifiedFiles.GetPerforceRevisionRange(new ModifiedFilesRange.ChangeRange(100)));

	[TestMethod]
	public void PerforceRevisionRangeRejectsLoreOnlyRanges()
	{
		Assert.ThrowsExactly<AutomationException>(() => ModifiedFiles.GetPerforceRevisionRange(new ModifiedFilesRange.LorePreflight()));
		Assert.ThrowsExactly<AutomationException>(() => ModifiedFiles.GetPerforceRevisionRange(new ModifiedFilesRange.SinceLoreCommit("abc123")));
	}

	[TestMethod]
	public void LoreMaxChangeIsClampedToTheSyncedChange()
	{
		Assert.AreEqual(150, ModifiedFiles.GetLoreMaxChange(200, 150));
		Assert.AreEqual(120, ModifiedFiles.GetLoreMaxChange(120, 150));
		Assert.AreEqual(150, ModifiedFiles.GetLoreMaxChange(null, 150));
	}

	[TestMethod]
	public void PathSpecEllipsisMatchesAnyDepth()
	{
		string[] files = ["Engine/Source/A.cpp", "Engine/Source/Runtime/Core/B.cpp", "Engine/Config/C.ini", "FortniteGame/Source/D.cpp"];
		Assert.IsTrue(ModifiedFiles.FilterByPathSpec(files, "Engine/Source/...").SetEquals(["Engine/Source/A.cpp", "Engine/Source/Runtime/Core/B.cpp"]));
		Assert.IsTrue(ModifiedFiles.FilterByPathSpec(files, "....cpp").SetEquals(["Engine/Source/A.cpp", "Engine/Source/Runtime/Core/B.cpp", "FortniteGame/Source/D.cpp"]));
		Assert.AreEqual(4, ModifiedFiles.FilterByPathSpec(files, "...").Count);
	}

	[TestMethod]
	public void PathSpecWildcardStaysWithinOneSegment()
	{
		string[] files = ["Engine/Source/A.cpp", "Engine/Source/Runtime/B.cpp", "Engine/Source/A.h"];
		Assert.IsTrue(ModifiedFiles.FilterByPathSpec(files, "Engine/Source/*.cpp").SetEquals(["Engine/Source/A.cpp"]));
	}

	[TestMethod]
	public void PathSpecIgnoresCaseLeadingSlashAndBackslashes()
	{
		string[] files = ["Engine/Source/A.cpp"];
		Assert.AreEqual(1, ModifiedFiles.FilterByPathSpec(files, "engine/source/...").Count);
		Assert.AreEqual(1, ModifiedFiles.FilterByPathSpec(files, "/Engine/Source/...").Count);
		Assert.AreEqual(1, ModifiedFiles.FilterByPathSpec(files, "Engine\\Source\\...").Count);
	}

	[TestMethod]
	public void PathSpecTreatsOtherCharactersLiterally()
	{
		string[] files = ["Engine/Source/A.cpp", "Engine/Source/AXcpp", "Engine/Source/A+B.cpp"];
		Assert.IsTrue(ModifiedFiles.FilterByPathSpec(files, "Engine/Source/A.cpp").SetEquals(["Engine/Source/A.cpp"]));
		Assert.IsTrue(ModifiedFiles.FilterByPathSpec(files, "Engine/Source/A+B.cpp").SetEquals(["Engine/Source/A+B.cpp"]));
	}
}
