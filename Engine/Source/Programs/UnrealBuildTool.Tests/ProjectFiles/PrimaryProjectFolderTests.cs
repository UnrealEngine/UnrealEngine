// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for splitting the solution folder tree by project type
/// </summary>
[TestClass]
public class PrimaryProjectFolderTests
{
	/// <summary>
	/// Project file with no content
	/// </summary>
	/// <param name="projectFilePath">Path to the project file</param>
	private sealed class TestProjectFile(FileReference projectFilePath) : ProjectFile(projectFilePath, projectFilePath.Directory);

	/// <summary>
	/// Project file generator that writes nothing
	/// </summary>
	private sealed class TestProjectFileGenerator() : ProjectFileGenerator(null, new CSharpProjectCache(NullLogger.Instance))
	{
		/// <inheritdoc/>
		public override string ProjectFileExtension => ".test";

		/// <inheritdoc/>
		public override void CleanProjectFiles(DirectoryReference inPrimaryProjectDirectory, string inPrimaryProjectName, DirectoryReference inIntermediateProjectFilesDirectory, ILogger logger)
		{
		}

		/// <inheritdoc/>
		protected override ProjectFile AllocateProjectFile(FileReference initFilePath, DirectoryReference baseDir) => new TestProjectFile(initFilePath);

		/// <inheritdoc/>
		protected override bool WritePrimaryProjectFile(ProjectFile? ubtProject, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger) => true;
	}

	/// <summary>
	/// Root directory of the test projects
	/// </summary>
	private static readonly DirectoryReference s_root = DirectoryReference.Combine(DirectoryReference.GetCurrentDirectory(), "PrimaryProjectFolderTests");

	/// <summary>
	/// Creates a test project under the test root
	/// </summary>
	/// <param name="relativePath">Path of the project file relative to the test root</param>
	/// <returns>The project</returns>
	private static TestProjectFile MakeProject(string relativePath) => new(FileReference.Combine(s_root, relativePath));

	/// <summary>
	/// Whether a project is a C# project
	/// </summary>
	/// <param name="project">The project</param>
	/// <returns>True for a .csproj project</returns>
	private static bool IsCSharp(ProjectFile project) => project.ProjectFilePath.HasExtension(".csproj");

	/// <summary>
	/// Gets the names of the subfolders of a folder
	/// </summary>
	/// <param name="folder">The folder</param>
	/// <returns>The subfolder names, separated by commas</returns>
	private static string FolderNames(PrimaryProjectFolder folder) => String.Join(",", folder.SubFolders.Select(x => x.FolderName));

	/// <summary>
	/// Checks that a filtered clone keeps the matching projects, keeps folders with files, and drops empty folders
	/// </summary>
	[TestMethod]
	public void TestCloneWhereKeepsMatchingProjectsAndDropsEmptyFolders()
	{
		TestProjectFile game = MakeProject("Game/Game.vcxproj");
		TestProjectFile tool = MakeProject("Programs/Tool/Tool.vcxproj");
		TestProjectFile ubt = MakeProject("Programs/UnrealBuildTool/UnrealBuildTool.csproj");
		TestProjectFile rules = MakeProject("Rules/GameRules.csproj");

		PrimaryProjectFolder root = new(new TestProjectFileGenerator(), "<Root>");
		root.ChildProjects.Add(game);
		root.AddSubFolder("Programs").ChildProjects.AddRange([tool, ubt]);
		root.AddSubFolder("Rules").ChildProjects.Add(rules);
		root.AddSubFolder("Visualizers").Files.Add("Unreal.natvis");
		root.AddSubFolder("Empty");

		PrimaryProjectFolder cpp = root.CloneWhere(x => !IsCSharp(x));
		Assert.AreEqual("<Root>", cpp.FolderName);
		Assert.AreSame(game, cpp.ChildProjects.Single());
		Assert.AreEqual("Programs,Visualizers", FolderNames(cpp));
		Assert.AreSame(tool, cpp.SubFolders[0].ChildProjects.Single());
		Assert.AreEqual("Unreal.natvis", cpp.SubFolders[1].Files.Single());

		PrimaryProjectFolder csharp = root.CloneWhere(IsCSharp);
		Assert.AreEqual(0, csharp.ChildProjects.Count);
		Assert.AreEqual("Programs,Rules,Visualizers", FolderNames(csharp));
		Assert.AreSame(ubt, csharp.SubFolders[0].ChildProjects.Single());
		Assert.AreSame(rules, csharp.SubFolders[1].ChildProjects.Single());
	}

	/// <summary>
	/// Checks that two complementary filters put every project in exactly one clone
	/// </summary>
	[TestMethod]
	public void TestCloneWherePartitionsEveryProjectOnce()
	{
		PrimaryProjectFolder root = new(new TestProjectFileGenerator(), "<Root>");
		root.AddSubFolder("Engine/Programs").ChildProjects.AddRange([MakeProject("A/A.vcxproj"), MakeProject("B/B.csproj")]);
		root.AddSubFolder("Engine/Plugins/Nested").ChildProjects.Add(MakeProject("C/C.csproj"));
		root.AddSubFolder("Games").ChildProjects.Add(MakeProject("D/D.vcxproj"));

		PrimaryProjectFolder cppRoot = root.CloneWhere(x => !IsCSharp(x));
		PrimaryProjectFolder csharpRoot = root.CloneWhere(IsCSharp);
		Assert.AreEqual("Engine,Games", FolderNames(cppRoot));
		Assert.AreEqual("Programs", FolderNames(cppRoot.SubFolders[0]));
		Assert.AreEqual("Engine", FolderNames(csharpRoot));
		Assert.AreEqual("Programs,Plugins", FolderNames(csharpRoot.SubFolders[0]));

		ProjectFile[] all = [.. root.EnumerateAllDescendantProjects()];
		ProjectFile[] cpp = [.. cppRoot.EnumerateAllDescendantProjects()];
		ProjectFile[] csharp = [.. csharpRoot.EnumerateAllDescendantProjects()];
		Assert.AreEqual(4, all.Length);
		Assert.AreEqual(all.Length, cpp.Length + csharp.Length);
		Assert.IsTrue(all.All(x => cpp.Contains(x) ^ csharp.Contains(x)));
		Assert.IsTrue(cpp.All(x => !IsCSharp(x)));
		Assert.IsTrue(csharp.All(IsCSharp));
	}

	/// <summary>
	/// Checks that changing a clone leaves the source folder tree unchanged
	/// </summary>
	[TestMethod]
	public void TestCloneWhereDoesNotModifySource()
	{
		PrimaryProjectFolder root = new(new TestProjectFileGenerator(), "<Root>");
		root.AddSubFolder("Programs").ChildProjects.AddRange([MakeProject("A/A.vcxproj"), MakeProject("B/B.csproj")]);

		PrimaryProjectFolder clone = root.CloneWhere(IsCSharp);
		clone.SubFolders[0].ChildProjects.Clear();
		clone.AddSubFolder("Added");

		Assert.AreEqual("Programs", FolderNames(root));
		Assert.AreEqual(2, root.SubFolders[0].ChildProjects.Count);
	}
}
