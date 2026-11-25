// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the object IDs that the Xcode generator writes
/// </summary>
[TestClass]
public class XcodeProjectFileGeneratorTests
{
	/// <summary>
	/// Checks that a project gets the same IDs, in the same order, every time
	/// </summary>
	[TestMethod]
	public void TestStableGuidsRepeatForProject()
	{
		string[] first = MakeGuids(s_projectA, 3);
		string[] second = MakeGuids(s_projectA, 3);

		Assert.IsTrue(first.SequenceEqual(second));
		Assert.AreEqual(3, first.Distinct().Count());
		Assert.IsTrue(first.All(x => x.Length == 24 && x.All(c => Uri.IsHexDigit(c) && !Char.IsLower(c))));
	}

	/// <summary>
	/// Checks that two projects get different IDs
	/// </summary>
	[TestMethod]
	public void TestStableGuidsDifferBetweenProjects()
	{
		Assert.IsFalse(MakeGuids(s_projectA, 3).Intersect(MakeGuids(s_projectB, 3)).Any());
	}

	/// <summary>
	/// Checks that ending a nested scope continues the IDs of the outer project
	/// </summary>
	[TestMethod]
	public void TestNestedStableGuidsRestoreOuterProject()
	{
		string[] expected = MakeGuids(s_projectA, 2);
		string first;
		string second;
		using (XcodeProjectFileGenerator.BeginStableXcodeGuids(s_projectA))
		{
			first = XcodeProjectFileGenerator.MakeXcodeGuid();
			MakeGuids(s_projectB, 1);
			second = XcodeProjectFileGenerator.MakeXcodeGuid();
		}

		Assert.AreEqual(expected[0], first);
		Assert.AreEqual(expected[1], second);
	}

	private static readonly FileReference s_projectA = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "ProjectFiles", "A.xcodeproj");
	private static readonly FileReference s_projectB = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "ProjectFiles", "B.xcodeproj");

	/// <summary>
	/// Makes the first IDs of a project.
	/// </summary>
	/// <param name="projectFile">Project whose IDs to make</param>
	/// <param name="count">Number of IDs to make</param>
	/// <returns>The IDs in the order they were made</returns>
	private static string[] MakeGuids(FileReference projectFile, int count)
	{
		using IDisposable scope = XcodeProjectFileGenerator.BeginStableXcodeGuids(projectFile);
		return [.. Enumerable.Range(0, count).Select(_ => XcodeProjectFileGenerator.MakeXcodeGuid())];
	}
}
