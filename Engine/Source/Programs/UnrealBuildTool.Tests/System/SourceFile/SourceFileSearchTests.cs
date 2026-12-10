// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the exclusion of generated project files from source file searches
/// </summary>
[TestClass]
public class SourceFileSearchTests
{
	/// <summary>
	/// Directory of the test project
	/// </summary>
	static readonly DirectoryReference s_projectDirectory = DirectoryReference.Combine(DirectoryReference.GetCurrentDirectory(), "MyGame");

	/// <summary>
	/// Gets a file in the test project directory
	/// </summary>
	/// <param name="fragments">Path fragments relative to the project directory</param>
	/// <returns>The file</returns>
	static FileReference ProjectFile(params string[] fragments) => FileReference.Combine(s_projectDirectory, fragments);

	/// <summary>
	/// Checks that the generated file names cover the primary project files of every generator
	/// </summary>
	[TestMethod]
	public void TestGeneratedPrimaryProjectFileNamesIncludeEveryGenerator()
	{
		HashSet<string> names = SourceFileSearch.GetGeneratedPrimaryProjectFileNames(["MyGame"], "MyGameDir");
		string[] expected =
		[
			".vsconfig",
			".ignore",
			"CMakeLists.txt",
			"Makefile",
			"MyGameDir.kdev4",
			"MyGame.slnx",
			"Automation_MyGame.slnx",
			"DotNet_MyGame.slnx",
			"MyGame.code-workspace",
			"MyGame.pro",
			"MyGame.workspace",
			"MyGameCodeCompletionFolders.txt",
			"MyGameCodeLitePreProcessor.txt",
			"MyGame.wkst",
		];
		Assert.IsTrue(names.SetEquals(expected));
	}

	/// <summary>
	/// Checks that the generated file names compare like file system paths
	/// </summary>
	[TestMethod]
	public void TestGeneratedPrimaryProjectFileNamesIgnoreCase()
	{
		HashSet<string> names = SourceFileSearch.GetGeneratedPrimaryProjectFileNames(["MyGame"], "MyGame");
		Assert.AreSame(FileSystemReference.Comparer, names.Comparer);
	}

	/// <summary>
	/// Checks that the generated file names include the solutions of every primary project name
	/// </summary>
	[TestMethod]
	public void TestGeneratedPrimaryProjectFileNamesCoverEveryName()
	{
		HashSet<string> names = SourceFileSearch.GetGeneratedPrimaryProjectFileNames(["MyGame", "MyGame_Win64"], "MyGame");
		Assert.IsTrue(names.IsSupersetOf(["MyGame.slnx", "Automation_MyGame.slnx", "DotNet_MyGame.slnx", "MyGame_Win64.slnx", "Automation_MyGame_Win64.slnx", "DotNet_MyGame_Win64.slnx"]));
	}

	/// <summary>
	/// Checks that only generated primary project files in the project directory are excluded
	/// </summary>
	[TestMethod]
	public void TestExcludeGeneratedPrimaryProjectFilesKeepsHandWrittenFiles()
	{
		List<FileReference> files =
		[
			ProjectFile("MyGame.uproject"),
			ProjectFile("MyGame.png"),
			ProjectFile("MyGame.slnx"),
			ProjectFile("Automation_MyGame.slnx"),
			ProjectFile("DotNet_MyGame.slnx"),
			ProjectFile("mygame.code-workspace"),
			ProjectFile(".vsconfig"),
			ProjectFile("Tools.slnx"),
			ProjectFile("Team.code-workspace"),
			ProjectFile("Build", "CMakeLists.txt"),
		];
		FileReference[] expected =
		[
			ProjectFile("MyGame.uproject"),
			ProjectFile("MyGame.png"),
			ProjectFile("Tools.slnx"),
			ProjectFile("Team.code-workspace"),
			ProjectFile("Build", "CMakeLists.txt"),
		];
		Assert.IsTrue(SourceFileSearch.ExcludeGeneratedPrimaryProjectFiles(files, s_projectDirectory, null).SequenceEqual(expected));
	}

	/// <summary>
	/// Checks that the solutions of the primary project name are excluded
	/// </summary>
	[TestMethod]
	public void TestExcludeGeneratedPrimaryProjectFilesUsesPrimaryProjectName()
	{
		List<FileReference> files = [ProjectFile("MyGame.uproject"), ProjectFile("MyGame_Win64.slnx")];
		FileReference[] expected = [ProjectFile("MyGame.uproject")];
		Assert.IsTrue(SourceFileSearch.ExcludeGeneratedPrimaryProjectFiles(files, s_projectDirectory, null).SequenceEqual(files));
		Assert.IsTrue(SourceFileSearch.ExcludeGeneratedPrimaryProjectFiles(files, s_projectDirectory, "MyGame_Win64").SequenceEqual(expected));
	}

	/// <summary>
	/// Checks the exclusion in a directory without a .uproject file
	/// </summary>
	[TestMethod]
	public void TestExcludeGeneratedPrimaryProjectFilesWithoutProjectFile()
	{
		List<FileReference> files = [ProjectFile("MyGame.slnx"), ProjectFile("CMakeLists.txt")];
		FileReference[] expected = [ProjectFile("MyGame.slnx")];
		Assert.IsTrue(SourceFileSearch.ExcludeGeneratedPrimaryProjectFiles(files, s_projectDirectory, null).SequenceEqual(expected));
	}

	/// <summary>
	/// Checks that a file search skips generated project files and keeps hand-written ones
	/// </summary>
	[TestMethod]
	public void TestFindFilesSkipsGeneratedFiles()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		string[] fileNames =
		[
			"Module.cpp",
			"Tools.slnx",
			"Team.code-workspace",
			"UnrealEngine.csproj.props",
			"MyGame-Verse.code-workspace",
			"All-Verse.code-workspace",
			"MyGame.Automation.csproj.props",
			"MyPlugin.ubtplugin.csproj.props",
			"MyGame.sln",
		];
		foreach (string fileName in fileNames)
		{
			File.WriteAllText(Path.Combine(testDirectory.TemporaryDirectory, fileName), "");
		}

		List<FileReference> files = SourceFileSearch.FindFiles(new DirectoryReference(testDirectory.TemporaryDirectory), searchSubdirectories: false);
		string[] expected = ["Module.cpp", "Tools.slnx", "Team.code-workspace", "UnrealEngine.csproj.props"];
		Assert.IsTrue(files.Select(x => x.GetFileName()).Order(StringComparer.Ordinal).SequenceEqual(expected.Order(StringComparer.Ordinal)));
	}
}
