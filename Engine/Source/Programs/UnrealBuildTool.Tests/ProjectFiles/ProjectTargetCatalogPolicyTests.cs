// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the Default and Rider policies of the target catalog that project files are built from
/// </summary>
[TestClass]
public class ProjectTargetCatalogPolicyTests
{
	/// <summary>
	/// Checks that the Default policy puts the DefaultEditorTarget BEditor in the main project and AEditor in its own project, and that the Rider policy puts the first editor target AEditor in the main project and BEditor in its own project
	/// </summary>
	[TestMethod]
	public void DefaultEditorTargetBEditorGoesToMainProjectWithDefaultPolicyAndAEditorWithRiderPolicy()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		FileReference projectFile = CreateGameProject(new DirectoryReference(testRootDirectory.TemporaryDirectory), [("AEditor", GetTargetSource("AEditor", TargetType.Editor)), ("BEditor", GetTargetSource("BEditor", TargetType.Editor))], "[/Script/BuildSettings.BuildSettings]\nDefaultEditorTarget=BEditor\n");
		string projectName = projectFile.GetFileNameWithoutExtension();

		(CatalogResult defaultCatalog, CatalogResult riderCatalog) = RunCatalogs(projectFile);

		Assert.AreEqual(projectName, GetProjectNameOfTarget(defaultCatalog.GameProjects, "BEditor"));
		Assert.AreEqual("AEditor", GetProjectNameOfTarget(defaultCatalog.GameProjects, "AEditor"));
		Assert.AreEqual(projectName, GetProjectNameOfTarget(riderCatalog.GameProjects, "AEditor"));
		Assert.AreEqual("BEditor", GetProjectNameOfTarget(riderCatalog.GameProjects, "BEditor"));
	}

	/// <summary>
	/// Checks that the Default policy gives the game target ToolGame with bGenerateProgramProject a program project named ToolGame, and that the Rider policy puts it in the game's main project
	/// </summary>
	[TestMethod]
	public void GenerateProgramProjectTrueGivesToolGameProgramProjectWithDefaultPolicyAndMainProjectWithRiderPolicy()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		FileReference projectFile = CreateGameProject(new DirectoryReference(testRootDirectory.TemporaryDirectory), [("ToolGame", GetTargetSource("ToolGame", TargetType.Game, body: "\t\tbGenerateProgramProject = true;\n"))]);
		string projectName = projectFile.GetFileNameWithoutExtension();

		(CatalogResult defaultCatalog, CatalogResult riderCatalog) = RunCatalogs(projectFile);

		Assert.AreEqual(0, defaultCatalog.GameProjects.Count);
		Assert.AreEqual("ToolGame", GetProjectNameOfTarget(defaultCatalog.ProgramProjects.Values, "ToolGame"));
		Assert.AreEqual(0, riderCatalog.ProgramProjects.Count);
		Assert.AreEqual(projectName, GetProjectNameOfTarget(riderCatalog.GameProjects, "ToolGame"));
	}

	/// <summary>
	/// Checks that the Default policy leaves Android, which requires monolithic builds, out of the platforms of a modular editor target that supports Win64 and Android, and that the Rider policy keeps it
	/// </summary>
	[TestMethod]
	public void ModularEditorTargetSupportingWin64AndAndroidLosesAndroidWithDefaultPolicyAndKeepsItWithRiderPolicy()
	{
		Assert.IsTrue(UEBuildPlatform.PlatformRequiresMonolithicBuilds(UnrealTargetPlatform.Android));
		Assert.IsFalse(UEBuildPlatform.PlatformRequiresMonolithicBuilds(UnrealTargetPlatform.Win64));

		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		FileReference projectFile = CreateGameProject(new DirectoryReference(testRootDirectory.TemporaryDirectory), [("ModularEditor", GetTargetSource("ModularEditor", TargetType.Editor, body: "\t\tLinkType = TargetLinkType.Modular;\n", attributes: "[SupportedPlatforms(\"Win64\", \"Android\")]\n"))]);

		(CatalogResult defaultCatalog, CatalogResult riderCatalog) = RunCatalogs(projectFile);

		UnrealTargetPlatform[] defaultPlatforms = [UnrealTargetPlatform.Win64];
		UnrealTargetPlatform[] riderPlatforms = [UnrealTargetPlatform.Win64, UnrealTargetPlatform.Android];
		CollectionAssert.AreEqual(defaultPlatforms, GetTarget(defaultCatalog.GameProjects, "ModularEditor").SupportedPlatforms);
		CollectionAssert.AreEqual(riderPlatforms, GetTarget(riderCatalog.GameProjects, "ModularEditor").SupportedPlatforms);
	}

	/// <summary>
	/// Checks that the catalog rules and the rules of CreateRulesDelegate get the intermediate environment GenerateProjectFiles with the Default policy and Default with the Rider policy
	/// </summary>
	[TestMethod]
	public void RulesEnvironmentIsGenerateProjectFilesWithDefaultPolicyAndDefaultWithRiderPolicy()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		FileReference projectFile = CreateGameProject(new DirectoryReference(testRootDirectory.TemporaryDirectory), [("EnvironmentGame", GetTargetSource("EnvironmentGame", TargetType.Game, body: "\t\tSeenIntermediateEnvironment = target.IntermediateEnvironment;\n", members: "\tpublic UnrealIntermediateEnvironment SeenIntermediateEnvironment { get; }\n\n"))]);

		(CatalogResult defaultCatalog, CatalogResult riderCatalog) = RunCatalogs(projectFile);

		ProjectTarget defaultTarget = GetTarget(defaultCatalog.GameProjects, "EnvironmentGame");
		Assert.AreEqual(UnrealIntermediateEnvironment.GenerateProjectFiles, GetRulesProperty(defaultTarget.TargetRules, "SeenIntermediateEnvironment"));
		Assert.AreEqual(UnrealIntermediateEnvironment.GenerateProjectFiles, GetRulesProperty(defaultTarget.CreateRulesDelegate(UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development), "SeenIntermediateEnvironment"));
		ProjectTarget riderTarget = GetTarget(riderCatalog.GameProjects, "EnvironmentGame");
		Assert.AreEqual(UnrealIntermediateEnvironment.Default, GetRulesProperty(riderTarget.TargetRules, "SeenIntermediateEnvironment"));
		Assert.AreEqual(UnrealIntermediateEnvironment.Default, GetRulesProperty(riderTarget.CreateRulesDelegate(UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development), "SeenIntermediateEnvironment"));
	}

	/// <summary>
	/// Checks that the catalog rules and the rules of CreateRulesDelegate get an empty argument list with the Default policy and null arguments with the Rider policy
	/// </summary>
	[TestMethod]
	public void RulesArgumentsAreEmptyWithDefaultPolicyAndNullWithRiderPolicy()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		FileReference projectFile = CreateGameProject(new DirectoryReference(testRootDirectory.TemporaryDirectory), [("ArgumentsGame", GetTargetSource("ArgumentsGame", TargetType.Game, body: "\t\tSeenArgumentCount = target.Arguments?.Count;\n", members: "\tpublic int? SeenArgumentCount { get; }\n\n"))]);

		(CatalogResult defaultCatalog, CatalogResult riderCatalog) = RunCatalogs(projectFile);

		ProjectTarget defaultTarget = GetTarget(defaultCatalog.GameProjects, "ArgumentsGame");
		Assert.AreEqual(0, GetRulesProperty(defaultTarget.TargetRules, "SeenArgumentCount"));
		Assert.AreEqual(0, GetRulesProperty(defaultTarget.CreateRulesDelegate(UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development), "SeenArgumentCount"));
		ProjectTarget riderTarget = GetTarget(riderCatalog.GameProjects, "ArgumentsGame");
		Assert.IsNull(GetRulesProperty(riderTarget.TargetRules, "SeenArgumentCount"));
		Assert.IsNull(GetRulesProperty(riderTarget.CreateRulesDelegate(UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development), "SeenArgumentCount"));
	}

	/// <summary>
	/// Checks that the Rider policy puts the main project of a game at Intermediate\ProjectFiles\.Rider\(game name) under the game folder, without an extension
	/// </summary>
	[TestMethod]
	public void RiderPolicyPutsGameMainProjectAtGameIntermediateProjectFilesRiderGameNameWithoutExtension()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		FileReference projectFile = CreateGameProject(new DirectoryReference(testRootDirectory.TemporaryDirectory), [("RiderGame", GetTargetSource("RiderGame", TargetType.Game))]);

		CatalogResult riderCatalog = RunCatalogs(projectFile).Rider;

		Assert.AreEqual(FileReference.Combine(projectFile.Directory, "Intermediate", "ProjectFiles", ".Rider", projectFile.GetFileNameWithoutExtension()), riderCatalog.GameProjects.Single().ProjectFilePath);
	}

	/// <summary>
	/// Checks that a matching program Tool outside the folder of the -project= program project Host takes Host.uproject only when useOnlyGameProjectForMatchingPrograms is true
	/// </summary>
	[TestMethod]
	public void FindRulesProjectFileGivesToolHostUprojectOnlyWhenUseOnlyGameProjectForMatchingProgramsIsTrue()
	{
		DirectoryReference rootDirectory = DirectoryReference.Combine(new DirectoryReference(TestDirs.s_ubtTestFolderRoot), $"{TestDirs.UBTTestFolderPrefix}{Guid.NewGuid()}");
		FileReference targetFile = FileReference.Combine(rootDirectory, "Extra", "Tool", "Tool.Target.cs");
		FileReference hostProject = FileReference.Combine(rootDirectory, "Programs", "Host", "Host.uproject");

		Assert.IsNull(ProjectFileGenerator.FindRulesProjectFile(targetFile, [hostProject], hostProject, true, false));
		Assert.AreEqual(hostProject, ProjectFileGenerator.FindRulesProjectFile(targetFile, [hostProject], hostProject, true, true));
	}

	/// <summary>
	/// Writes a game project with the given targets
	/// </summary>
	/// <param name="rootDirectory">Directory of the project</param>
	/// <param name="targets">Name and rules source of each target</param>
	/// <param name="defaultEngineIni">Text of Config\DefaultEngine.ini, or null for none</param>
	/// <returns>The project file, whose name differs from every target name</returns>
	private static FileReference CreateGameProject(DirectoryReference rootDirectory, (string Name, string Source)[] targets, string? defaultEngineIni = null)
	{
		DirectoryReference sourceDirectory = DirectoryReference.Combine(rootDirectory, "Source");
		DirectoryReference.CreateDirectory(sourceDirectory);
		foreach ((string name, string source) in targets)
		{
			FileReference.WriteAllText(FileReference.Combine(sourceDirectory, $"{name}.Target.cs"), source);
		}
		if (defaultEngineIni != null)
		{
			DirectoryReference configDirectory = DirectoryReference.Combine(rootDirectory, "Config");
			DirectoryReference.CreateDirectory(configDirectory);
			FileReference.WriteAllText(FileReference.Combine(configDirectory, "DefaultEngine.ini"), defaultEngineIni);
		}
		FileReference projectFile = FileReference.Combine(rootDirectory, $"CatalogGame_{Guid.NewGuid():N}.uproject");
		FileReference.Copy(FileReference.Combine(TestDirs.Stubs, "UprojectStubs", "TestStub.uproject.ubttest"), projectFile);
		return projectFile;
	}

	/// <summary>
	/// Creates the source of target rules
	/// </summary>
	/// <param name="targetName">Name of the target</param>
	/// <param name="type">Type of the target</param>
	/// <param name="body">Statements that end the constructor</param>
	/// <param name="members">Members before the constructor</param>
	/// <param name="attributes">Attributes of the class</param>
	/// <returns>The source of the .Target.cs file</returns>
	private static string GetTargetSource(string targetName, TargetType type, string body = "", string members = "", string attributes = "")
	{
		return $"using UnrealBuildTool;\n\n{attributes}public class {targetName}Target : TargetRules\n{{\n{members}\tpublic {targetName}Target(TargetInfo target) : base(target)\n\t{{\n\t\tType = TargetType.{type};\n\t\tDefaultBuildSettings = BuildSettingsVersion.Latest;\n\t\tIncludeOrderVersion = EngineIncludeOrderVersion.Latest;\n{body}\t}}\n}}\n";
	}

	/// <summary>
	/// Runs the catalog of a game project's targets, in the order of their full names, with the Default policy and with the Rider policy
	/// </summary>
	/// <param name="projectFile">The game project</param>
	/// <returns>The catalog of each policy</returns>
	private static (CatalogResult Default, CatalogResult Rider) RunCatalogs(FileReference projectFile)
	{
		List<FileReference> targetFiles = [.. DirectoryReference.EnumerateFiles(DirectoryReference.Combine(projectFile.Directory, "Source"), "*.Target.cs").OrderBy(x => x.FullName, StringComparer.OrdinalIgnoreCase)];
		CatalogResult defaultCatalog = new TestProjectFileGenerator(projectFile).RunCatalog([projectFile], targetFiles);
		CatalogResult riderCatalog = new TestRiderProjectFileGenerator(projectFile).RunCatalog([projectFile], targetFiles);
		return (defaultCatalog, riderCatalog);
	}

	/// <summary>
	/// Gets the target with the given name from the only project that holds it
	/// </summary>
	/// <param name="projects">Projects of the catalog</param>
	/// <param name="targetName">Name of the target</param>
	/// <returns>The target</returns>
	private static ProjectTarget GetTarget(IEnumerable<ProjectFile> projects, string targetName)
	{
		return projects.SelectMany(x => x.ProjectTargets.OfType<ProjectTarget>()).Single(x => x.Name == targetName);
	}

	/// <summary>
	/// Gets the name of the only project that holds the target with the given name
	/// </summary>
	/// <param name="projects">Projects of the catalog</param>
	/// <param name="targetName">Name of the target</param>
	/// <returns>The project file name without extensions</returns>
	private static string GetProjectNameOfTarget(IEnumerable<ProjectFile> projects, string targetName)
	{
		return projects.Single(x => x.ProjectTargets.OfType<ProjectTarget>().Any(y => y.Name == targetName)).ProjectFilePath.GetFileNameWithoutAnyExtensions();
	}

	/// <summary>
	/// Gets the value of a property that the rules source declares
	/// </summary>
	/// <param name="rules">The target rules</param>
	/// <param name="propertyName">Name of the property</param>
	/// <returns>The value of the property</returns>
	private static object? GetRulesProperty(TargetRules? rules, string propertyName)
	{
		Assert.IsNotNull(rules);
		PropertyInfo? property = rules.GetType().GetProperty(propertyName);
		Assert.IsNotNull(property, $"{rules.GetType().Name} has no property {propertyName}");
		return property.GetValue(rules);
	}

	/// <summary>
	/// The projects that the catalog returns
	/// </summary>
	private sealed class CatalogResult
	{
		/// <summary>
		/// The engine projects
		/// </summary>
		public List<ProjectFile> EngineProjects { get; } = [];

		/// <summary>
		/// The game projects
		/// </summary>
		public List<ProjectFile> GameProjects { get; } = [];

		/// <summary>
		/// The program projects, by target file
		/// </summary>
		public Dictionary<FileReference, ProjectFile> ProgramProjects { get; } = [];
	}

	/// <summary>
	/// Project file with no content
	/// </summary>
	/// <param name="projectFilePath">Path to the project file</param>
	private sealed class TestProjectFile(FileReference projectFilePath) : ProjectFile(projectFilePath, projectFilePath.Directory);

	/// <summary>
	/// Base project file generator that writes nothing and runs the catalog with the Default policy
	/// </summary>
	/// <param name="gameProject">The project given with -project=</param>
	private sealed class TestProjectFileGenerator(FileReference gameProject) : ProjectFileGenerator(gameProject, new CSharpProjectCache(NullLogger.Instance))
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

		/// <summary>
		/// Runs the catalog
		/// </summary>
		/// <param name="allGames">All game projects</param>
		/// <param name="allTargetFiles">The target files, in order</param>
		/// <returns>The projects of the catalog</returns>
		public CatalogResult RunCatalog(List<FileReference> allGames, List<FileReference> allTargetFiles)
		{
			CatalogResult catalog = new();
			AddProjectsForAllTargets(new PlatformProjectGeneratorCollection(), allGames, allTargetFiles, [], catalog.EngineProjects, catalog.GameProjects, projectFileToUProjectFile: [], catalog.ProgramProjects, rulesAssemblies: [], new TestLogger());
			return catalog;
		}
	}

	/// <summary>
	/// Rider project file generator that runs the catalog with the Rider policy
	/// </summary>
	/// <param name="gameProject">The project given with -project=</param>
	private sealed class TestRiderProjectFileGenerator(FileReference gameProject) : RiderProjectFileGenerator(gameProject, new CSharpProjectCache(NullLogger.Instance), new CommandLineArguments([]))
	{
		/// <summary>
		/// Runs the catalog
		/// </summary>
		/// <param name="allGames">All game projects</param>
		/// <param name="allTargetFiles">The target files, in order</param>
		/// <returns>The projects of the catalog</returns>
		public CatalogResult RunCatalog(List<FileReference> allGames, List<FileReference> allTargetFiles)
		{
			CatalogResult catalog = new();
			AddProjectsForAllTargets(new PlatformProjectGeneratorCollection(), allGames, allTargetFiles, [], catalog.EngineProjects, catalog.GameProjects, projectFileToUProjectFile: [], catalog.ProgramProjects, rulesAssemblies: [], new TestLogger());
			return catalog;
		}
	}
}
