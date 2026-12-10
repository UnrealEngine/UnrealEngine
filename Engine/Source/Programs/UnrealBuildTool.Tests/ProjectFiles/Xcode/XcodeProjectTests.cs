// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;
using UnrealBuildTool.XcodeProjectXcconfig;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the response files of the Xcode project
/// </summary>
[TestClass]
public class XcodeProjectTests
{
	/// <summary>
	/// Checks that the response file of Alpha with the toolchain definition ALPHA=1 and the toolchain undefinition BETA has -DALPHA=1, then -UBETA, after -DMONOLITHIC_BUILD=1
	/// </summary>
	[TestMethod]
	public void ResponseFileOfAlphaHasToolchainDefinitionAlphaEquals1ThenUndefinitionBetaAfterMonolithicBuild()
	{
		string text = GetResponseFileOfAlpha(new ToolchainDefines(["ALPHA=1"], ["BETA"]));

		StringAssert.Contains(text, " -D__INTELLISENSE__ -DMONOLITHIC_BUILD=1 -DALPHA=1 -UBETA", StringComparison.Ordinal);
	}

	/// <summary>
	/// Checks that the response file of Alpha quotes the toolchain definition ALPHA with the value "a b"
	/// </summary>
	[TestMethod]
	public void ResponseFileOfAlphaQuotesToolchainDefinitionAlphaWithTheValueAB()
	{
		string text = GetResponseFileOfAlpha(new ToolchainDefines(["ALPHA=a b"], []));

		StringAssert.Contains(text, " -D\"ALPHA=a b\"", StringComparison.Ordinal);
	}

	/// <summary>
	/// Checks that the response file of Alpha without toolchain defines has only the two IntelliSense definitions and no undefinition
	/// </summary>
	[TestMethod]
	public void ResponseFileOfAlphaWithNoToolchainDefinesHasOnlyTheTwoIntelliSenseDefinitions()
	{
		string text = GetResponseFileOfAlpha(new ToolchainDefines([], []));

		StringAssert.Contains(text, " -D__INTELLISENSE__ -DMONOLITHIC_BUILD=1 -fno-rtti", StringComparison.Ordinal);
		Assert.IsFalse(text.Contains(" -U", StringComparison.Ordinal), text);
	}

	/// <summary>
	/// Adds Alpha of a stub target with a stub compile environment, then its toolchain defines, to the data of a new Xcode project in a test directory, and writes the response file of its batch
	/// </summary>
	/// <param name="toolchainDefines">The toolchain defines of Alpha</param>
	/// <returns>The text of the response file</returns>
	private static string GetResponseFileOfAlpha(ToolchainDefines toolchainDefines)
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		UEBuildTarget target = TestStubTargets.CreateStubTarget(rootDirectory, [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		UEBuildModuleCPP module = target.Binaries[0].Modules.OfType<UEBuildModuleCPP>().Single(x => x.Name == "Alpha");
		UnrealData unrealData = new(FileReference.Combine(rootDirectory, "Test.xcodeproj"), false, false, "", "", false);

		unrealData.AddModuleForIntelliSense(module, TestStubTargets.CreateGlobalCompileEnvironment());
		unrealData.AddToolchainDefinesForIntelliSense(module, toolchainDefines);
		UnrealBatchedFiles batch = unrealData.BatchedFiles[module.Rules.Target.Platform].Single();
		batch.GenerateResponseFile();

		return FileReference.ReadAllText(batch.ResponseFile);
	}
}
