// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

[TestClass]
public class AutoRTFMModuleDefaultsTests
{
	private static readonly string s_vfsRoot = OperatingSystem.IsWindows() ? "Z:/UEVFS" : "/UEVFS";

	// A program's project directory sits inside the root directory, so a path under it has a virtual spelling
	// through either root, and only the one through the project root matches the include paths.
	private static readonly DirectoryReference s_projectDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Programs", "TestProgram");
	private static readonly DirectoryReference s_generatedDirectory = DirectoryReference.Combine(s_projectDirectory, "Intermediate", "Build", "Win64", "TestProgram", "Inc", "Core");
	private static readonly DirectoryReference s_engineModuleDirectory = DirectoryReference.Combine(Unreal.EngineSourceDirectory, "Runtime", "Core");

	// An SDK installed outside the root directory, reached through a module's ExtraRootPath.
	private static readonly DirectoryReference s_extraRootDirectory = DirectoryReference.Combine(Unreal.RootDirectory.ParentDirectory!, "TestSdk");
	private static readonly DirectoryReference s_extraIncludeDirectory = DirectoryReference.Combine(s_extraRootDirectory, "include");

	private static CppRootPaths MakeGlobalRootPaths(bool useVfs)
	{
		CppRootPaths rootPaths = new() { bUseVfs = useVfs };
		rootPaths[CppRootPathFolder.Root] = Unreal.RootDirectory;
		return rootPaths;
	}

	private static List<string> GetSpellings(bool useVfs, DirectoryReference? projectDirectory, IEnumerable<(string id, string path)?> extraRootPaths, DirectoryReference directory)
	{
		UEBuildTarget.AutoRTFMRootPathTables tables = new(MakeGlobalRootPaths(useVfs), projectDirectory, extraRootPaths);
		return tables.GetSpellings(new TestToolChain(new TestLogger()), directory);
	}

	[TestMethod]
	public void TestWithoutVfsEveryTableSpellsAlike()
	{
		CollectionAssert.AreEqual(
			new[] { "../Programs/TestProgram/Intermediate/Build/Win64/TestProgram/Inc/Core" },
			GetSpellings(false, s_projectDirectory, [("TestSdk", s_extraRootDirectory.FullName)], s_generatedDirectory));
	}

	[TestMethod]
	public void TestProjectDirectoryIsSpelledThroughProjectRoot()
	{
		CollectionAssert.AreEqual(
			new[] { $"{s_vfsRoot}/TestProgram/Intermediate/Build/Win64/TestProgram/Inc/Core" },
			GetSpellings(true, s_projectDirectory, [("TestSdk", s_extraRootDirectory.FullName)], s_generatedDirectory));
	}

	[TestMethod]
	public void TestDirectoryOutsideProjectHasOneVirtualSpelling()
	{
		CollectionAssert.AreEqual(
			new[] { $"{s_vfsRoot}/Root/Engine/Source/Runtime/Core" },
			GetSpellings(true, s_projectDirectory, [("TestSdk", s_extraRootDirectory.FullName)], s_engineModuleDirectory));
	}

	[TestMethod]
	public void TestTargetWithoutProjectHasOneVirtualSpelling()
	{
		CollectionAssert.AreEqual(
			new[] { $"{s_vfsRoot}/Root/Engine/Programs/TestProgram/Intermediate/Build/Win64/TestProgram/Inc/Core" },
			GetSpellings(true, null, [], s_generatedDirectory));
	}

	[TestMethod]
	public void TestExtraRootDirectoryHasHostAndVirtualSpellings()
	{
		CollectionAssert.AreEqual(
			new[]
			{
				s_extraIncludeDirectory.FullName.Replace('\\', '/'),
				$"{s_vfsRoot}/TestSdk/include",
			},
			GetSpellings(true, s_projectDirectory, [("TestSdk", s_extraRootDirectory.FullName)], s_extraIncludeDirectory));
	}

	[TestMethod]
	public void TestMissingAndRepeatedExtraRootsAddNoSpellings()
	{
		CollectionAssert.AreEqual(
			new[]
			{
				s_extraIncludeDirectory.FullName.Replace('\\', '/'),
				$"{s_vfsRoot}/TestSdk/include",
			},
			GetSpellings(true, s_projectDirectory, [null, ("TestSdk", s_extraRootDirectory.FullName), null, ("TestSdk", s_extraRootDirectory.FullName)], s_extraIncludeDirectory));
	}
}
