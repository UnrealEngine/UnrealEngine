// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text;
using EpicGames.Core;
using Microsoft.Build.Construction;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the typed hooks of the platform project generators, whose base implementations use the string hooks
/// </summary>
[TestClass]
public class PlatformProjectGeneratorTests
{
	/// <summary>
	/// The condition of the configuration that the hooks get
	/// </summary>
	private const string Condition = "'$(Configuration)|$(Platform)'=='Development|Win64'";

	/// <summary>
	/// The Condition attribute of the configuration, as text, that the hooks with a condition string get
	/// </summary>
	private const string ConditionString = "Condition=\"" + Condition + "\"";

	/// <summary>
	/// Path of the .uproject file that the user file hooks get
	/// </summary>
	private const string UProjectPath = "TestStub.uproject";

	/// <summary>
	/// Key of the AppendVisualStudioPreDefaultProperties overload with a configuration in the calls of <see cref="GetTypedHooks"/>
	/// </summary>
	private const string AppendPreDefaultPropertiesWithConfiguration = nameof(PlatformProjectGenerator.AppendVisualStudioPreDefaultProperties) + "(Configuration)";

	/// <summary>
	/// Text that is not well-formed XML
	/// </summary>
	private const string MalformedText = "<Unclosed>";

	/// <summary>
	/// Checks that the typed system include hook of a generator that overrides only the string hook returns the two paths of the string hook in their order
	/// </summary>
	[TestMethod]
	public void GetSystemIncludeSearchPathsReturnsStringHookPaths()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [], out _);
		StringHookProjectGenerator generator = new(new TestLogger());

		List<string> expected = [.. generator.GetSystemIncludePaths(target)];
		List<string> actual = [.. generator.GetSystemIncludeSearchPaths(target)];

		Assert.AreEqual(2, expected.Count);
		CollectionAssert.AreEqual(expected, actual);
	}

	/// <summary>
	/// Checks that the typed system include hook of a generator that overrides no hook returns no path
	/// </summary>
	[TestMethod]
	public void GetSystemIncludeSearchPathsEmptyWithoutOverride()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [], out _);
		EmptyProjectGenerator generator = new(new TestLogger());

		Assert.AreEqual(0, generator.GetSystemIncludeSearchPaths(target).Count);
	}

	/// <summary>
	/// Checks that AppendGameProperties appends to a property group the GenerateGameProperties property of Win64 Development Game
	/// </summary>
	[TestMethod]
	public void AppendGamePropertiesAppendsStringHookText()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		(DirectoryReference rootDirectory, FileReference targetRulesPath, _, _) = GetPaths(testRootDirectory);
		StringHookProjectGenerator generator = new(new TestLogger());
		UnrealTargetPlatform platform = UnrealTargetPlatform.Win64;
		UnrealTargetConfiguration configuration = UnrealTargetConfiguration.Development;
		TargetType targetType = TargetType.Game;

		AssertAppends(project => generator.AppendGameProperties(platform, configuration, targetType, rootDirectory, targetRulesPath, MSBuildFile.AppendPropertyGroup(project)), GetPropertyText(nameof(PlatformProjectGenerator.GenerateGameProperties), configuration, targetType, rootDirectory.GetDirectoryName(), targetRulesPath.GetFileName()));
	}

	/// <summary>
	/// Checks that AppendVisualStudioPreDefaultProperties without a configuration appends to a property group the GetVisualStudioPreDefaultString property of Win64
	/// </summary>
	[TestMethod]
	public void AppendPreDefaultPropertiesAppendsPlatformText()
	{
		StringHookProjectGenerator generator = new(new TestLogger());
		UnrealTargetPlatform platform = UnrealTargetPlatform.Win64;

		AssertAppends(project => generator.AppendVisualStudioPreDefaultProperties(platform, MSBuildFile.AppendPropertyGroup(project)), GetPropertyText(nameof(PlatformProjectGenerator.GetVisualStudioPreDefaultString), platform));
	}

	/// <summary>
	/// Checks that AppendVisualStudioPreDefaultProperties with a configuration appends to a property group the GetVisualStudioPreDefaultString property of Win64 Development
	/// </summary>
	[TestMethod]
	public void AppendPreDefaultPropertiesAppendsConfigurationText()
	{
		StringHookProjectGenerator generator = new(new TestLogger());
		UnrealTargetPlatform platform = UnrealTargetPlatform.Win64;
		UnrealTargetConfiguration configuration = UnrealTargetConfiguration.Development;

		AssertAppends(project => generator.AppendVisualStudioPreDefaultProperties(platform, configuration, MSBuildFile.AppendPropertyGroup(project)), GetPropertyText(nameof(PlatformProjectGenerator.GetVisualStudioPreDefaultString), platform, configuration));
	}

	/// <summary>
	/// Checks that AppendVisualStudioPlatformToolsetProperties appends to a property group the GetVisualStudioPlatformToolsetString property of Win64 Development
	/// </summary>
	[TestMethod]
	public void AppendPlatformToolsetAppendsStringHookText()
	{
		StringHookProjectGenerator generator = new(new TestLogger());
		PlatformProjectGenerator.VSSettings vsSettings = CreateVSSettings();

		AssertAppends(project => generator.AppendVisualStudioPlatformToolsetProperties(vsSettings, MSBuildFile.AppendPropertyGroup(project)), GetPropertyText(nameof(PlatformProjectGenerator.GetVisualStudioPlatformToolsetString), vsSettings.Platform, vsSettings.Configuration));
	}

	/// <summary>
	/// Checks that AppendAdditionalVisualStudioPropertyGroups appends to a file the GetAdditionalVisualStudioPropertyGroups property group of Win64 Development
	/// </summary>
	[TestMethod]
	public void AppendAdditionalPropertyGroupsAppendsStringHookText()
	{
		StringHookProjectGenerator generator = new(new TestLogger());
		PlatformProjectGenerator.VSSettings vsSettings = CreateVSSettings();

		AssertAppends(project => generator.AppendAdditionalVisualStudioPropertyGroups(vsSettings, project), GetPropertyText(nameof(PlatformProjectGenerator.GetAdditionalVisualStudioPropertyGroups), vsSettings.Platform, vsSettings.Configuration));
	}

	/// <summary>
	/// Checks that AppendVisualStudioPathsEntries appends to a property group the GetVisualStudioPathsEntries property of Win64 Development Game
	/// </summary>
	[TestMethod]
	public void AppendPathsEntriesAppendsStringHookText()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		(_, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath) = GetPaths(testRootDirectory);
		StringHookProjectGenerator generator = new(new TestLogger());
		PlatformProjectGenerator.VSSettings vsSettings = CreateVSSettings();
		TargetType targetType = TargetType.Game;

		AssertAppends(project => generator.AppendVisualStudioPathsEntries(vsSettings, targetType, targetRulesPath, projectFilePath, nmakeOutputPath, MSBuildFile.AppendPropertyGroup(project)), GetPropertyText(nameof(PlatformProjectGenerator.GetVisualStudioPathsEntries), vsSettings.Platform, vsSettings.Configuration, targetType, targetRulesPath.GetFileName(), projectFilePath.GetFileName(), nmakeOutputPath.GetFileName()));
	}

	/// <summary>
	/// Checks that AppendVisualStudioImportGroupProperties appends to a file a PropertySheets import group with its condition that holds the GetVisualStudioImportGroupProperties import of Win64 Development
	/// </summary>
	[TestMethod]
	public void AppendImportGroupPropertiesAppendsPropertySheetsGroup()
	{
		StringHookProjectGenerator generator = new(new TestLogger());
		PlatformProjectGenerator.VSSettings vsSettings = CreateVSSettings();

		AssertAppends(project => generator.AppendVisualStudioImportGroupProperties(vsSettings, Condition, project), $"<ImportGroup {ConditionString} Label=\"PropertySheets\">", $"<Import Project=\"{nameof(PlatformProjectGenerator.GetVisualStudioImportGroupProperties)}.{String.Join('|', vsSettings.Platform, vsSettings.Configuration)}.props\" />");
	}

	/// <summary>
	/// Checks that AppendVisualStudioGlobalProperties appends to a file the GetVisualStudioGlobalProperties property group of Win64 Development
	/// </summary>
	[TestMethod]
	public void AppendGlobalPropertiesAppendsStringHookText()
	{
		StringHookProjectGenerator generator = new(new TestLogger());
		PlatformProjectGenerator.VSSettings vsSettings = CreateVSSettings();

		AssertAppends(project => generator.AppendVisualStudioGlobalProperties(vsSettings, project), GetPropertyText(nameof(PlatformProjectGenerator.GetVisualStudioGlobalProperties), vsSettings.Platform, vsSettings.Configuration));
	}

	/// <summary>
	/// Checks that AppendVisualStudioTargetOverrides appends to a file the GetVisualStudioTargetOverrides property group of Win64 Development
	/// </summary>
	[TestMethod]
	public void AppendTargetOverridesAppendsStringHookText()
	{
		StringHookProjectGenerator generator = new(new TestLogger());
		PlatformProjectGenerator.VSSettings vsSettings = CreateVSSettings();

		AssertAppends(project => generator.AppendVisualStudioTargetOverrides(vsSettings, project), GetPropertyText(nameof(PlatformProjectGenerator.GetVisualStudioTargetOverrides), vsSettings.Platform, vsSettings.Configuration));
	}

	/// <summary>
	/// Checks that AppendVisualStudioLayoutDirSection appends to a file the GetVisualStudioLayoutDirSection property group of Win64 Development Game, with the condition it gets
	/// </summary>
	[TestMethod]
	public void AppendLayoutDirSectionKeepsCondition()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		(_, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath) = GetPaths(testRootDirectory);
		StringHookProjectGenerator generator = new(new TestLogger());
		PlatformProjectGenerator.VSSettings vsSettings = CreateVSSettings();
		TargetType targetType = TargetType.Game;

		AssertAppends(project => generator.AppendVisualStudioLayoutDirSection(vsSettings, ConditionString, targetType, targetRulesPath, projectFilePath, nmakeOutputPath, project), $"<PropertyGroup {ConditionString}>", GetPropertyText(nameof(PlatformProjectGenerator.GetVisualStudioLayoutDirSection), vsSettings.Platform, vsSettings.Configuration, targetType, targetRulesPath.GetFileName(), projectFilePath.GetFileName(), nmakeOutputPath.GetFileName()));
	}

	/// <summary>
	/// Checks that AppendVisualStudioOutputManifestSection appends to a file the GetVisualStudioOutputManifestSection property group of Win64 Development Game
	/// </summary>
	[TestMethod]
	public void AppendOutputManifestSectionAppendsStringHookText()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		(_, FileReference targetRulesPath, FileReference projectFilePath, _) = GetPaths(testRootDirectory);
		StringHookProjectGenerator generator = new(new TestLogger());
		PlatformProjectGenerator.VSSettings vsSettings = CreateVSSettings();
		TargetType targetType = TargetType.Game;

		AssertAppends(project => generator.AppendVisualStudioOutputManifestSection(vsSettings, targetType, targetRulesPath, projectFilePath, project), GetPropertyText(nameof(PlatformProjectGenerator.GetVisualStudioOutputManifestSection), vsSettings.Platform, vsSettings.Configuration, targetType, targetRulesPath.GetFileName(), projectFilePath.GetFileName()));
	}

	/// <summary>
	/// Checks that AppendVisualStudioUserFileElements appends to a user file the GetVisualStudioUserFileStrings property group of Win64 Development, with the condition it gets
	/// </summary>
	[TestMethod]
	public void AppendUserFileElementsKeepsCondition()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		(DirectoryReference rootDirectory, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath) = GetPaths(testRootDirectory);
		TestStubTargets.CreateStubTarget(rootDirectory, [], out TargetRules targetRules);
		StringHookProjectGenerator generator = new(new TestLogger());
		PlatformProjectGenerator.VisualStudioUserFileSettings userFileSettings = new();
		PlatformProjectGenerator.VSSettings vsSettings = CreateVSSettings();

		AssertAppends(userFile => generator.AppendVisualStudioUserFileElements(userFileSettings, vsSettings, ConditionString, targetRules, targetRulesPath, projectFilePath, nmakeOutputPath, targetRules.Name, UProjectPath, null, userFile), $"<PropertyGroup {ConditionString}>", GetPropertyText(nameof(PlatformProjectGenerator.GetVisualStudioUserFileStrings), vsSettings.Platform, vsSettings.Configuration, targetRules.Name, targetRulesPath.GetFileName(), projectFilePath.GetFileName(), nmakeOutputPath.GetFileName(), targetRules.Name, UProjectPath, null));
	}

	/// <summary>
	/// Checks that AppendVisualStudioTargets appends to a file the GetVisualStudioTargetsString target of Win64 with no configurations
	/// </summary>
	[TestMethod]
	public void AppendTargetsAppendsStringHookText()
	{
		StringHookProjectGenerator generator = new(new TestLogger());
		UnrealTargetPlatform platform = UnrealTargetPlatform.Win64;
		List<ProjectBuildConfiguration> configurations = [];

		AssertAppends(project => generator.AppendVisualStudioTargets(platform, configurations, project), $"<Target Name=\"{nameof(PlatformProjectGenerator.GetVisualStudioTargetsString)}{String.Join('|', platform, configurations.Count)}\" />");
	}

	/// <summary>
	/// Checks that each typed Visual Studio hook of a generator that overrides no hook appends nothing to a file or to its property group
	/// </summary>
	[TestMethod]
	public void TypedHooksAppendNothingWithoutOverride()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		foreach ((string typedHook, Action<ProjectRootElement, ProjectPropertyGroupElement> append) in GetTypedHooks(new EmptyProjectGenerator(new TestLogger()), testRootDirectory))
		{
			AssertAppendsNothing(typedHook, append);
		}
	}

	/// <summary>
	/// Checks that a typed Visual Studio hook of a generator whose string hooks write malformed text throws a build exception that names the string hook and Win64
	/// </summary>
	/// <param name="typedHook">Key of the typed hook in the calls of <see cref="GetTypedHooks"/></param>
	/// <param name="stringHook">Name of the string hook that the exception names</param>
	[TestMethod]
	[DataRow(nameof(PlatformProjectGenerator.AppendGameProperties), nameof(PlatformProjectGenerator.GenerateGameProperties))]
	[DataRow(nameof(PlatformProjectGenerator.AppendVisualStudioPreDefaultProperties), nameof(PlatformProjectGenerator.GetVisualStudioPreDefaultString))]
	[DataRow(AppendPreDefaultPropertiesWithConfiguration, nameof(PlatformProjectGenerator.GetVisualStudioPreDefaultString))]
	[DataRow(nameof(PlatformProjectGenerator.AppendVisualStudioPlatformToolsetProperties), nameof(PlatformProjectGenerator.GetVisualStudioPlatformToolsetString))]
	[DataRow(nameof(PlatformProjectGenerator.AppendAdditionalVisualStudioPropertyGroups), nameof(PlatformProjectGenerator.GetAdditionalVisualStudioPropertyGroups))]
	[DataRow(nameof(PlatformProjectGenerator.AppendVisualStudioPathsEntries), nameof(PlatformProjectGenerator.GetVisualStudioPathsEntries))]
	[DataRow(nameof(PlatformProjectGenerator.AppendVisualStudioImportGroupProperties), nameof(PlatformProjectGenerator.GetVisualStudioImportGroupProperties))]
	[DataRow(nameof(PlatformProjectGenerator.AppendVisualStudioGlobalProperties), nameof(PlatformProjectGenerator.GetVisualStudioGlobalProperties))]
	[DataRow(nameof(PlatformProjectGenerator.AppendVisualStudioTargetOverrides), nameof(PlatformProjectGenerator.GetVisualStudioTargetOverrides))]
	[DataRow(nameof(PlatformProjectGenerator.AppendVisualStudioLayoutDirSection), nameof(PlatformProjectGenerator.GetVisualStudioLayoutDirSection))]
	[DataRow(nameof(PlatformProjectGenerator.AppendVisualStudioOutputManifestSection), nameof(PlatformProjectGenerator.GetVisualStudioOutputManifestSection))]
	[DataRow(nameof(PlatformProjectGenerator.AppendVisualStudioUserFileElements), nameof(PlatformProjectGenerator.GetVisualStudioUserFileStrings))]
	[DataRow(nameof(PlatformProjectGenerator.AppendVisualStudioTargets), nameof(PlatformProjectGenerator.GetVisualStudioTargetsString))]
	public void TypedHookThrowsNamingStringHookForMalformedText(string typedHook, string stringHook)
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		Dictionary<string, Action<ProjectRootElement, ProjectPropertyGroupElement>> typedHooks = GetTypedHooks(new MalformedProjectGenerator(new TestLogger()), testRootDirectory);
		ProjectRootElement project = MSBuildFile.Create();
		ProjectPropertyGroupElement propertyGroup = MSBuildFile.AppendPropertyGroup(project);

		BuildException exception = Assert.ThrowsExactly<BuildException>(() => typedHooks[typedHook](project, propertyGroup));

		StringAssert.Contains(exception.Message, $"{stringHook} of {CreateVSSettings().Platform}", StringComparison.Ordinal);
	}

	/// <summary>
	/// Checks that AppendGamePlatformSpecificProperties appends to a property group the GenerateGameProperties property of the generator registered for Win64
	/// </summary>
	[TestMethod]
	public void AppendGamePlatformPropertiesUsesRegisteredGenerator()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		(DirectoryReference rootDirectory, FileReference targetRulesPath, _, _) = GetPaths(testRootDirectory);
		ILogger logger = new TestLogger();
		UnrealTargetPlatform platform = UnrealTargetPlatform.Win64;
		PlatformProjectGeneratorCollection collection = new();
		collection.RegisterPlatformProjectGenerator(platform, new StringHookProjectGenerator(logger), logger);
		UnrealTargetConfiguration configuration = UnrealTargetConfiguration.Development;
		TargetType targetType = TargetType.Game;

		AssertAppends(project => collection.AppendGamePlatformSpecificProperties(platform, configuration, targetType, rootDirectory, targetRulesPath, MSBuildFile.AppendPropertyGroup(project)), GetPropertyText(nameof(PlatformProjectGenerator.GenerateGameProperties), configuration, targetType, rootDirectory.GetDirectoryName(), targetRulesPath.GetFileName()));
	}

	/// <summary>
	/// Checks that AppendGamePlatformSpecificProperties appends nothing for Linux to a property group when only Win64 has a registered generator
	/// </summary>
	[TestMethod]
	public void AppendGamePlatformPropertiesSkipsUnregisteredPlatform()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		(DirectoryReference rootDirectory, FileReference targetRulesPath, _, _) = GetPaths(testRootDirectory);
		ILogger logger = new TestLogger();
		PlatformProjectGeneratorCollection collection = new();
		collection.RegisterPlatformProjectGenerator(UnrealTargetPlatform.Win64, new StringHookProjectGenerator(logger), logger);
		List<UnrealTargetPlatform> expectedPlatforms = [UnrealTargetPlatform.Win64];
		CollectionAssert.AreEqual(expectedPlatforms, collection.GetRegisteredPlatforms());

		AssertAppendsNothing(nameof(PlatformProjectGeneratorCollection.AppendGamePlatformSpecificProperties), (_, propertyGroup) => collection.AppendGamePlatformSpecificProperties(UnrealTargetPlatform.Linux, UnrealTargetConfiguration.Development, TargetType.Game, rootDirectory, targetRulesPath, propertyGroup));
	}

	/// <summary>
	/// Creates the settings of Win64 Development with the default project file format and no architecture
	/// </summary>
	/// <returns>The settings</returns>
	private static PlatformProjectGenerator.VSSettings CreateVSSettings() => new(UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, VCProjectFileFormat.Default, null);

	/// <summary>
	/// Gets the paths that the hooks get, in a test directory. The files need not exist.
	/// </summary>
	/// <param name="testRootDirectory">The test directory</param>
	/// <returns>The test directory, the .target.cs file, the project file and the NMake output</returns>
	private static (DirectoryReference RootDirectory, FileReference TargetRulesPath, FileReference ProjectFilePath, FileReference NMakeOutputPath) GetPaths(SafeTestDirectory testRootDirectory)
	{
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		return (rootDirectory, FileReference.Combine(rootDirectory, "Source", "TestStubEditor.Target.cs"), FileReference.Combine(rootDirectory, "TestStubEditor.vcxproj"), FileReference.Combine(rootDirectory, "Binaries", "Win64", "TestStubEditor.exe"));
	}

	/// <summary>
	/// Gets a call of each typed Visual Studio hook of a generator for Win64 Development Game, keyed by the name of the hook. Each call gets a file and a property group of the file, and passes the hook the one that it takes.
	/// </summary>
	/// <param name="generator">The generator</param>
	/// <param name="testRootDirectory">The test directory for the paths and the target rules that the hooks get</param>
	/// <returns>The calls</returns>
	private static Dictionary<string, Action<ProjectRootElement, ProjectPropertyGroupElement>> GetTypedHooks(PlatformProjectGenerator generator, SafeTestDirectory testRootDirectory)
	{
		(DirectoryReference rootDirectory, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath) = GetPaths(testRootDirectory);
		PlatformProjectGenerator.VSSettings vsSettings = CreateVSSettings();
		UnrealTargetPlatform platform = vsSettings.Platform;
		UnrealTargetConfiguration configuration = vsSettings.Configuration;
		TargetType targetType = TargetType.Game;
		return new()
		{
			[nameof(PlatformProjectGenerator.AppendGameProperties)] = (_, propertyGroup) => generator.AppendGameProperties(platform, configuration, targetType, rootDirectory, targetRulesPath, propertyGroup),
			[nameof(PlatformProjectGenerator.AppendVisualStudioPreDefaultProperties)] = (_, propertyGroup) => generator.AppendVisualStudioPreDefaultProperties(platform, propertyGroup),
			[AppendPreDefaultPropertiesWithConfiguration] = (_, propertyGroup) => generator.AppendVisualStudioPreDefaultProperties(platform, configuration, propertyGroup),
			[nameof(PlatformProjectGenerator.AppendVisualStudioPlatformToolsetProperties)] = (_, propertyGroup) => generator.AppendVisualStudioPlatformToolsetProperties(vsSettings, propertyGroup),
			[nameof(PlatformProjectGenerator.AppendAdditionalVisualStudioPropertyGroups)] = (project, _) => generator.AppendAdditionalVisualStudioPropertyGroups(vsSettings, project),
			[nameof(PlatformProjectGenerator.AppendVisualStudioPathsEntries)] = (_, propertyGroup) => generator.AppendVisualStudioPathsEntries(vsSettings, targetType, targetRulesPath, projectFilePath, nmakeOutputPath, propertyGroup),
			[nameof(PlatformProjectGenerator.AppendVisualStudioImportGroupProperties)] = (project, _) => generator.AppendVisualStudioImportGroupProperties(vsSettings, Condition, project),
			[nameof(PlatformProjectGenerator.AppendVisualStudioGlobalProperties)] = (project, _) => generator.AppendVisualStudioGlobalProperties(vsSettings, project),
			[nameof(PlatformProjectGenerator.AppendVisualStudioTargetOverrides)] = (project, _) => generator.AppendVisualStudioTargetOverrides(vsSettings, project),
			[nameof(PlatformProjectGenerator.AppendVisualStudioLayoutDirSection)] = (project, _) => generator.AppendVisualStudioLayoutDirSection(vsSettings, ConditionString, targetType, targetRulesPath, projectFilePath, nmakeOutputPath, project),
			[nameof(PlatformProjectGenerator.AppendVisualStudioOutputManifestSection)] = (project, _) => generator.AppendVisualStudioOutputManifestSection(vsSettings, targetType, targetRulesPath, projectFilePath, project),
			[nameof(PlatformProjectGenerator.AppendVisualStudioUserFileElements)] = (project, _) =>
			{
				TestStubTargets.CreateStubTarget(rootDirectory, [], out TargetRules targetRules);
				generator.AppendVisualStudioUserFileElements(new PlatformProjectGenerator.VisualStudioUserFileSettings(), vsSettings, ConditionString, targetRules, targetRulesPath, projectFilePath, nmakeOutputPath, targetRules.Name, UProjectPath, null, project);
			},
			[nameof(PlatformProjectGenerator.AppendVisualStudioTargets)] = (project, _) => generator.AppendVisualStudioTargets(platform, [], project),
		};
	}

	/// <summary>
	/// Gets the text of a property whose value joins values with '|', as the test generator writes it
	/// </summary>
	/// <param name="name">Name of the property</param>
	/// <param name="values">The values, where null is an empty string</param>
	/// <returns>The text of the property</returns>
	private static string GetPropertyText(string name, params object?[] values) => $"<{name}>{String.Join('|', values)}</{name}>";

	/// <summary>
	/// Checks that the saved text of a new file holds the given texts after a hook appends to it
	/// </summary>
	/// <param name="append">Calls the hook with the file</param>
	/// <param name="expectedTexts">Texts that the saved file holds</param>
	private static void AssertAppends(Action<ProjectRootElement> append, params string[] expectedTexts)
	{
		ProjectRootElement project = MSBuildFile.Create();

		append(project);

		string text = MSBuildFile.Save(project);
		foreach (string expectedText in expectedTexts)
		{
			StringAssert.Contains(text, expectedText, StringComparison.Ordinal);
		}
	}

	/// <summary>
	/// Checks that a hook appends nothing to a new file or to its property group
	/// </summary>
	/// <param name="hookName">Name of the hook, for the failure message</param>
	/// <param name="append">Calls the hook with the file and the property group</param>
	private static void AssertAppendsNothing(string hookName, Action<ProjectRootElement, ProjectPropertyGroupElement> append)
	{
		ProjectRootElement project = MSBuildFile.Create();
		ProjectPropertyGroupElement propertyGroup = MSBuildFile.AppendPropertyGroup(project);
		string expected = MSBuildFile.Save(project);

		append(project, propertyGroup);

		Assert.AreEqual(expected, MSBuildFile.Save(project), hookName);
	}

	/// <summary>
	/// Platform project generator for Win64 whose string hooks each write one element named after the hook, with the values of their parameters joined with '|'
	/// </summary>
	/// <param name="logger">Logger for output</param>
	private sealed class StringHookProjectGenerator(ILogger logger) : PlatformProjectGenerator(logger)
	{
		/// <inheritdoc/>
		public override IEnumerable<UnrealTargetPlatform> GetPlatforms() => [UnrealTargetPlatform.Win64];

		/// <inheritdoc/>
		public override IList<string> GetSystemIncludePaths(UEBuildTarget inTarget) => [$"{inTarget.TargetName}/Include", $"{inTarget.TargetName}/Include/c++/v1"];

		/// <inheritdoc/>
		public override void GenerateGameProperties(UnrealTargetConfiguration configuration, StringBuilder vcProjectFileContent, TargetType targetType, DirectoryReference rootDirectory, FileReference targetFilePath) => vcProjectFileContent.Append(GetProperty(nameof(GenerateGameProperties), configuration.ToString(), targetType.ToString(), rootDirectory.GetDirectoryName(), targetFilePath.GetFileName()));

		/// <inheritdoc/>
		public override void GetVisualStudioPreDefaultString(UnrealTargetPlatform inPlatform, StringBuilder projectFileBuilder) => projectFileBuilder.Append(GetProperty(nameof(GetVisualStudioPreDefaultString), inPlatform.ToString()));

		/// <inheritdoc/>
		public override void GetVisualStudioPreDefaultString(UnrealTargetPlatform inPlatform, UnrealTargetConfiguration inConfiguration, StringBuilder projectFileBuilder) => projectFileBuilder.Append(GetProperty(nameof(GetVisualStudioPreDefaultString), inPlatform.ToString(), inConfiguration.ToString()));

		/// <inheritdoc/>
		public override void GetVisualStudioPlatformToolsetString(VSSettings inVSSettings, StringBuilder projectFileBuilder) => projectFileBuilder.Append(GetProperty(nameof(GetVisualStudioPlatformToolsetString), inVSSettings.Platform.ToString(), inVSSettings.Configuration.ToString()));

		/// <inheritdoc/>
		public override void GetAdditionalVisualStudioPropertyGroups(VSSettings inVSSettings, StringBuilder projectFileBuilder) => projectFileBuilder.Append(GetPropertyGroup(null, nameof(GetAdditionalVisualStudioPropertyGroups), inVSSettings.Platform.ToString(), inVSSettings.Configuration.ToString()));

		/// <inheritdoc/>
		public override void GetVisualStudioPathsEntries(VSSettings inVSSettings, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath, StringBuilder projectFileBuilder) => projectFileBuilder.Append(GetProperty(nameof(GetVisualStudioPathsEntries), inVSSettings.Platform.ToString(), inVSSettings.Configuration.ToString(), targetType.ToString(), targetRulesPath.GetFileName(), projectFilePath.GetFileName(), nmakeOutputPath.GetFileName()));

		/// <inheritdoc/>
		public override void GetVisualStudioImportGroupProperties(VSSettings inVSSettings, StringBuilder projectFileBuilder) => projectFileBuilder.Append($"<Import Project=\"{nameof(GetVisualStudioImportGroupProperties)}.{JoinValues(inVSSettings.Platform.ToString(), inVSSettings.Configuration.ToString())}.props\" />");

		/// <inheritdoc/>
		public override void GetVisualStudioGlobalProperties(VSSettings inVSSettings, StringBuilder projectFileBuilder) => projectFileBuilder.Append(GetPropertyGroup(null, nameof(GetVisualStudioGlobalProperties), inVSSettings.Platform.ToString(), inVSSettings.Configuration.ToString()));

		/// <inheritdoc/>
		public override void GetVisualStudioTargetOverrides(VSSettings inVSSettings, StringBuilder projectFileBuilder) => projectFileBuilder.Append(GetPropertyGroup(null, nameof(GetVisualStudioTargetOverrides), inVSSettings.Platform.ToString(), inVSSettings.Configuration.ToString()));

		/// <inheritdoc/>
		public override string GetVisualStudioLayoutDirSection(VSSettings inVSSettings, string inConditionString, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath) => GetPropertyGroup(inConditionString, nameof(GetVisualStudioLayoutDirSection), inVSSettings.Platform.ToString(), inVSSettings.Configuration.ToString(), targetType.ToString(), targetRulesPath.GetFileName(), projectFilePath.GetFileName(), nmakeOutputPath.GetFileName());

		/// <inheritdoc/>
		public override string GetVisualStudioOutputManifestSection(VSSettings inVSSettings, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath) => GetPropertyGroup(null, nameof(GetVisualStudioOutputManifestSection), inVSSettings.Platform.ToString(), inVSSettings.Configuration.ToString(), targetType.ToString(), targetRulesPath.GetFileName(), projectFilePath.GetFileName());

		/// <inheritdoc/>
		public override string GetVisualStudioUserFileStrings(VisualStudioUserFileSettings vcUserFileSettings, VSSettings inVSSettings, string inConditionString, TargetRules inTargetRules, FileReference targetRulesPath, FileReference projectFilePath, FileReference? nmakeOutputPath, string projectName, string uprojectPath, string? foreignUProjectPath) => GetPropertyGroup(inConditionString, nameof(GetVisualStudioUserFileStrings), inVSSettings.Platform.ToString(), inVSSettings.Configuration.ToString(), inTargetRules.Name, targetRulesPath.GetFileName(), projectFilePath.GetFileName(), nmakeOutputPath?.GetFileName(), projectName, uprojectPath, foreignUProjectPath);

		/// <inheritdoc/>
		public override void GetVisualStudioTargetsString(UnrealTargetPlatform inPlatform, List<ProjectBuildConfiguration> inPlatformConfigurations, StringBuilder projectFileBuilder) => projectFileBuilder.Append($"<Target Name=\"{nameof(GetVisualStudioTargetsString)}{JoinValues(inPlatform.ToString(), inPlatformConfigurations.Count.ToString(CultureInfo.InvariantCulture))}\" />");

		/// <summary>
		/// Joins values with '|'
		/// </summary>
		/// <param name="values">The values, where null is an empty string</param>
		/// <returns>The joined values</returns>
		private static string JoinValues(params string?[] values) => String.Join('|', values);

		/// <summary>
		/// Gets the text of a property whose value joins values with '|'
		/// </summary>
		/// <param name="name">Name of the property</param>
		/// <param name="values">The values, where null is an empty string</param>
		/// <returns>The text of the property</returns>
		private static string GetProperty(string name, params string?[] values) => $"<{name}>{JoinValues(values)}</{name}>";

		/// <summary>
		/// Gets the text of a property group that holds a property whose value joins values with '|'
		/// </summary>
		/// <param name="conditionString">The Condition attribute of the property group, as text, or null for none</param>
		/// <param name="name">Name of the property</param>
		/// <param name="values">The values, where null is an empty string</param>
		/// <returns>The text of the property group</returns>
		private static string GetPropertyGroup(string? conditionString, string name, params string?[] values) => $"<PropertyGroup{(conditionString == null ? "" : " " + conditionString)}>{GetProperty(name, values)}</PropertyGroup>";
	}

	/// <summary>
	/// Platform project generator for Win64 that overrides no hook
	/// </summary>
	/// <param name="logger">Logger for output</param>
	private sealed class EmptyProjectGenerator(ILogger logger) : PlatformProjectGenerator(logger)
	{
		/// <inheritdoc/>
		public override IEnumerable<UnrealTargetPlatform> GetPlatforms() => [UnrealTargetPlatform.Win64];
	}

	/// <summary>
	/// Platform project generator for Win64 whose Visual Studio string hooks each write text that is not well-formed XML
	/// </summary>
	/// <param name="logger">Logger for output</param>
	private sealed class MalformedProjectGenerator(ILogger logger) : PlatformProjectGenerator(logger)
	{
		/// <inheritdoc/>
		public override IEnumerable<UnrealTargetPlatform> GetPlatforms() => [UnrealTargetPlatform.Win64];

		/// <inheritdoc/>
		public override void GenerateGameProperties(UnrealTargetConfiguration configuration, StringBuilder vcProjectFileContent, TargetType targetType, DirectoryReference rootDirectory, FileReference targetFilePath) => vcProjectFileContent.Append(MalformedText);

		/// <inheritdoc/>
		public override void GetVisualStudioPreDefaultString(UnrealTargetPlatform inPlatform, StringBuilder projectFileBuilder) => projectFileBuilder.Append(MalformedText);

		/// <inheritdoc/>
		public override void GetVisualStudioPreDefaultString(UnrealTargetPlatform inPlatform, UnrealTargetConfiguration inConfiguration, StringBuilder projectFileBuilder) => projectFileBuilder.Append(MalformedText);

		/// <inheritdoc/>
		public override void GetVisualStudioPlatformToolsetString(VSSettings inVSSettings, StringBuilder projectFileBuilder) => projectFileBuilder.Append(MalformedText);

		/// <inheritdoc/>
		public override void GetAdditionalVisualStudioPropertyGroups(VSSettings inVSSettings, StringBuilder projectFileBuilder) => projectFileBuilder.Append(MalformedText);

		/// <inheritdoc/>
		public override void GetVisualStudioPathsEntries(VSSettings inVSSettings, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath, StringBuilder projectFileBuilder) => projectFileBuilder.Append(MalformedText);

		/// <inheritdoc/>
		public override void GetVisualStudioImportGroupProperties(VSSettings inVSSettings, StringBuilder projectFileBuilder) => projectFileBuilder.Append(MalformedText);

		/// <inheritdoc/>
		public override void GetVisualStudioGlobalProperties(VSSettings inVSSettings, StringBuilder projectFileBuilder) => projectFileBuilder.Append(MalformedText);

		/// <inheritdoc/>
		public override void GetVisualStudioTargetOverrides(VSSettings inVSSettings, StringBuilder projectFileBuilder) => projectFileBuilder.Append(MalformedText);

		/// <inheritdoc/>
		public override string GetVisualStudioLayoutDirSection(VSSettings inVSSettings, string inConditionString, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath) => MalformedText;

		/// <inheritdoc/>
		public override string GetVisualStudioOutputManifestSection(VSSettings inVSSettings, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath) => MalformedText;

		/// <inheritdoc/>
		public override string GetVisualStudioUserFileStrings(VisualStudioUserFileSettings vcUserFileSettings, VSSettings inVSSettings, string inConditionString, TargetRules inTargetRules, FileReference targetRulesPath, FileReference projectFilePath, FileReference? nmakeOutputPath, string projectName, string uprojectPath, string? foreignUProjectPath) => MalformedText;

		/// <inheritdoc/>
		public override void GetVisualStudioTargetsString(UnrealTargetPlatform inPlatform, List<ProjectBuildConfiguration> inPlatformConfigurations, StringBuilder projectFileBuilder) => projectFileBuilder.Append(MalformedText);
	}
}
