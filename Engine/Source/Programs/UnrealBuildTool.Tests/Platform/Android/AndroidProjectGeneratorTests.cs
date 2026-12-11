// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the system include paths that the Android project generator gives a target
/// </summary>
[TestClass]
public class AndroidProjectGeneratorTests
{
	/// <summary>
	/// Checks that an Android target with the architectures x64 and arm64 gets the system include paths of an Android target with only x64, which differ from those of an Android target with only arm64
	/// </summary>
	[TestMethod]
	public void GetSystemIncludeSearchPathsUsesFirstArchitecture()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [], out _);
		target.Platform = UnrealTargetPlatform.Android;
		AndroidProjectGenerator generator = new(new CommandLineArguments(["-noagde"]), new TestLogger());
		target.Architectures = new UnrealArchitectures(UnrealArch.Arm64);
		List<string> arm64Paths = [.. generator.GetSystemIncludeSearchPaths(target)];
		target.Architectures = new UnrealArchitectures(UnrealArch.X64);
		List<string> expected = [.. generator.GetSystemIncludeSearchPaths(target)];

		target.Architectures = new UnrealArchitectures([UnrealArch.X64, UnrealArch.Arm64]);
		List<string> actual = [.. generator.GetSystemIncludeSearchPaths(target)];

		CollectionAssert.AreNotEqual(arm64Paths, expected);
		CollectionAssert.AreEqual(expected, actual);
	}
}
