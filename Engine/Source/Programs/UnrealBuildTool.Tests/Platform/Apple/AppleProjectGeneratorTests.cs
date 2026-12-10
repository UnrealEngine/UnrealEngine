// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the system include paths that the Apple project generators give a target
/// </summary>
[TestClass]
public class AppleProjectGeneratorTests
{
	/// <summary>
	/// Checks that a Mac target with the architectures arm64 and x64 gets the system include paths of a Mac target with only arm64
	/// </summary>
	[TestMethod]
	[OSCondition(OperatingSystems.OSX)]
	public void GetSystemIncludePathsReturnsTheArm64PathsForAMacTargetWithArm64AndX64()
	{
		if (!UEBuildPlatform.TryGetBuildPlatform(UnrealTargetPlatform.Mac, out UEBuildPlatform? buildPlatform) || buildPlatform.HasRequiredSDKsInstalled() != SDKStatus.Valid)
		{
			Assert.Inconclusive($"The SDK of {UnrealTargetPlatform.Mac} is not valid on this machine");
		}

		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [], out _);
		target.Platform = UnrealTargetPlatform.Mac;
		MacProjectGenerator generator = new(new CommandLineArguments([]), new TestLogger());
		target.Architectures = new UnrealArchitectures(UnrealArch.Arm64);
		List<string> expected = [.. generator.GetSystemIncludePaths(target)];

		target.Architectures = new UnrealArchitectures([UnrealArch.Arm64, UnrealArch.X64]);
		List<string> actual = [.. generator.GetSystemIncludePaths(target)];

		Assert.AreNotEqual(0, expected.Count);
		CollectionAssert.AreEqual(expected, actual);
	}
}
