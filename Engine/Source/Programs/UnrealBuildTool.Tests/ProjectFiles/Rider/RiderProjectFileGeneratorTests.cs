// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the options of Rider project generation
/// </summary>
[TestClass]
public class RiderProjectFileGeneratorTests
{
	/// <summary>
	/// Saves the process-wide flag that ConfigureProjectFileGeneration sets
	/// </summary>
	[TestInitialize]
	public void SaveGenerateProjectFiles()
	{
		_generateProjectFiles = ProjectFileGenerator.GenerateProjectFiles;
	}

	/// <summary>
	/// Restores the process-wide flag that ConfigureProjectFileGeneration sets
	/// </summary>
	[TestCleanup]
	public void RestoreGenerateProjectFiles()
	{
		ProjectFileGenerator.GenerateProjectFiles = _generateProjectFiles;
	}

	/// <summary>
	/// Checks that -Game makes Rider generate the project files of a single game, without the engine programs
	/// </summary>
	[TestMethod]
	public void TestGameArgumentGeneratesGameProjectFiles()
	{
		TestRiderProjectFileGenerator generator = new(s_gameProject);
		generator.ConfigureProjectFileGeneration(["-Rider", "-Game"]);
		Assert.IsTrue(generator.GeneratingGameProjectFiles);
		Assert.IsFalse(generator.IncludesEnginePrograms);
	}

	/// <summary>
	/// Checks that Rider generates the project files of every game and the engine programs without -Game
	/// </summary>
	[TestMethod]
	public void TestNoGameArgumentGeneratesAllProjectFiles()
	{
		TestRiderProjectFileGenerator generator = new(s_gameProject);
		generator.ConfigureProjectFileGeneration(["-Rider"]);
		Assert.IsFalse(generator.GeneratingGameProjectFiles);
		Assert.IsTrue(generator.IncludesEnginePrograms);
	}

	/// <summary>
	/// Checks that -Game without a game project is an error
	/// </summary>
	[TestMethod]
	public void TestGameArgumentRequiresGameProject()
	{
		TestRiderProjectFileGenerator generator = new(null);
		Assert.ThrowsExactly<BuildException>(() => generator.ConfigureProjectFileGeneration(["-Rider", "-Game"]));
	}

	/// <summary>
	/// Checks that without a game project a project file goes to Engine\Intermediate\ProjectFiles\.Rider\(name)
	/// </summary>
	[TestMethod]
	public void TestProjectLocationWithoutGameProjectIsEngineIntermediateProjectFilesRiderName()
	{
		TestRiderProjectFileGenerator generator = new(null);
		Assert.AreEqual(FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "ProjectFiles", ".Rider", "Name"), generator.ProjectLocation("Name"));
	}

	private static readonly FileReference s_gameProject = new("/NotARealPath/Game/Game.uproject");

	private bool _generateProjectFiles;

	/// <summary>
	/// Rider project generator that shows whether the engine programs are included and gives project locations
	/// </summary>
	/// <param name="gameProject">Game project to generate project files for, or null</param>
	private sealed class TestRiderProjectFileGenerator(FileReference? gameProject)
		: RiderProjectFileGenerator(gameProject, new CSharpProjectCache(NullLogger.Instance), new CommandLineArguments([]))
	{
		/// <summary>
		/// Whether the engine programs are included
		/// </summary>
		public bool IncludesEnginePrograms => IncludeEnginePrograms;

		/// <summary>
		/// Gets the location of a project file
		/// </summary>
		/// <param name="baseName">The base name of the project file</param>
		/// <returns>The project file</returns>
		public FileReference ProjectLocation(string baseName) => GetProjectLocation(baseName);
	}
}
