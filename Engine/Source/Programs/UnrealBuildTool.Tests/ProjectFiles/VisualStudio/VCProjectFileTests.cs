// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Build.Construction;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the .vcxproj and property sheet helpers of the Visual Studio project generator
/// </summary>
[TestClass]
public partial class VCProjectFileTests
{
	/// <summary>
	/// The XML namespace of MSBuild project files
	/// </summary>
	private static readonly XNamespace s_msBuildNamespace = "http://schemas.microsoft.com/developer/msbuild/2003";

	/// <summary>
	/// The condition of the Development|Android property group of a .vcxproj.user file
	/// </summary>
	private const string DevelopmentAndroidCondition = "'$(Configuration)|$(Platform)'=='Development|Android'";

	/// <summary>
	/// The condition of the DebugGame|Android property group of a .vcxproj.user file
	/// </summary>
	private const string DebugGameAndroidCondition = "'$(Configuration)|$(Platform)'=='DebugGame|Android'";

	/// <summary>
	/// An empty AndroidDebugTarget property, as the Android project generator writes it
	/// </summary>
	private const string EmptyAndroidDebugTargetLine = "    <AndroidDebugTarget />";

	/// <summary>
	/// A stale AndroidLldbStartupCommands property
	/// </summary>
	private const string StaleLldbStartupCommandsLine = "    <AndroidLldbStartupCommands>stale;$(AndroidLldbStartupCommands)</AndroidLldbStartupCommands>";

	/// <summary>
	/// A stale AndroidPostApkInstallCommands property
	/// </summary>
	private const string StalePostApkInstallCommandsLine = "    <AndroidPostApkInstallCommands>stale;$(AndroidPostApkInstallCommands)</AndroidPostApkInstallCommands>";

	/// <summary>
	/// An AndroidLldbStartupCommands property in the form that the Android project generator writes
	/// </summary>
	private const string LldbStartupCommandsLine = "    <AndroidLldbStartupCommands>command script import \"C:\\UE\\Engine\\Extras\\LLDBDataFormatters\\UEDataFormatters_2ByteChars.py\";$(AndroidLldbStartupCommands)</AndroidLldbStartupCommands>";

	/// <summary>
	/// An AndroidPostApkInstallCommands property in the form that the Android project generator writes
	/// </summary>
	private const string PostApkInstallCommandsLine = "    <AndroidPostApkInstallCommands>CALL \"C:\\UE\\Engine\\Build\\BatchFiles\\RunUAT.bat\" BuildCookRun -project=\"C:\\UE\\Game\\Game.uproject\" -device=\"$([System.String]::Concat($(AndroidDebugTarget), \"::\").Split(':')[1])\";$(AndroidPostApkInstallCommands)</AndroidPostApkInstallCommands>";

	/// <summary>
	/// Checks that no AdditionalOptions override is appended when the options equal the default
	/// </summary>
	[TestMethod]
	public void TestAppendAdditionalOptionsOverrideAppendsNothingForDefaultOptions()
	{
		ProjectRootElement root = MSBuildFile.Create();
		VCProjectFile.AppendAdditionalOptionsOverride(root, "Development_Editor|x64", "/std:c++20 /permissive-", "/std:c++20 /permissive-");
		Assert.AreEqual(0, root.Children.Count);
	}

	/// <summary>
	/// Checks that an appended AdditionalOptions override is conditioned on the configuration and the platform
	/// </summary>
	[TestMethod]
	public void TestAppendAdditionalOptionsOverrideUsesConfigurationAndPlatformCondition()
	{
		ProjectRootElement root = MSBuildFile.Create();
		VCProjectFile.AppendAdditionalOptionsOverride(root, "Linux_Development|x64", "/std:c++20 ", "/std:c++20  /permissive-");
		string expected = MSBuildFileTests.GetProjectText(
			"  <PropertyGroup Condition=\"'$(Configuration)|$(Platform)'=='Linux_Development|x64'\">",
			"    <AdditionalOptions>/std:c++20 </AdditionalOptions>",
			"  </PropertyGroup>");
		Assert.AreEqual(expected, MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that the undefinition options of no names are empty
	/// </summary>
	[TestMethod]
	public void UndefinitionOptionsAreEmptyForNoNames()
	{
		Assert.AreEqual(String.Empty, VCProjectFile.GetUndefinitionOptions([]));
	}

	/// <summary>
	/// Checks that the undefinition options of ALPHA and BETA are " /UALPHA /UBETA"
	/// </summary>
	[TestMethod]
	public void UndefinitionOptionsAreSpaceSlashUAlphaSpaceSlashUBetaForAlphaAndBeta()
	{
		Assert.AreEqual(" /UALPHA /UBETA", VCProjectFile.GetUndefinitionOptions(["ALPHA", "BETA"]));
	}

	/// <summary>
	/// Checks that the shared kind is Literal when no configuration has a derivable command line
	/// </summary>
	[TestMethod]
	public void SharedNMakeCommandLineKindIsLiteralWithoutDerivableConfigurations()
	{
		Assert.AreEqual(NMakeCommandLineKind.Literal, VCProjectFile.GetSharedNMakeCommandLineKind([]));
		Assert.AreEqual(NMakeCommandLineKind.Literal, VCProjectFile.GetSharedNMakeCommandLineKind([NMakeCommandLineKind.Literal, NMakeCommandLineKind.Literal]));
	}

	/// <summary>
	/// Checks that Literal configurations do not change the shared kind of the other configurations
	/// </summary>
	[TestMethod]
	public void SharedNMakeCommandLineKindIgnoresLiteralConfigurations()
	{
		Assert.AreEqual(NMakeCommandLineKind.Standard, VCProjectFile.GetSharedNMakeCommandLineKind([NMakeCommandLineKind.Literal, NMakeCommandLineKind.Standard, NMakeCommandLineKind.Standard]));
		Assert.AreEqual(NMakeCommandLineKind.Test, VCProjectFile.GetSharedNMakeCommandLineKind([NMakeCommandLineKind.Test, NMakeCommandLineKind.Literal]));
	}

	/// <summary>
	/// Checks that the shared kind is Literal when test and non-test configurations are mixed
	/// </summary>
	[TestMethod]
	public void SharedNMakeCommandLineKindIsLiteralForMixedTargets()
	{
		Assert.AreEqual(NMakeCommandLineKind.Literal, VCProjectFile.GetSharedNMakeCommandLineKind([NMakeCommandLineKind.Standard, NMakeCommandLineKind.Test]));
		Assert.AreEqual(NMakeCommandLineKind.Literal, VCProjectFile.GetSharedNMakeCommandLineKind([NMakeCommandLineKind.Test, NMakeCommandLineKind.Literal, NMakeCommandLineKind.Standard, NMakeCommandLineKind.Test]));
	}

	/// <summary>
	/// Checks that the shared props file name is derived only from its content
	/// </summary>
	[TestMethod]
	public void SharedPropsFileNameDependsOnlyOnContent()
	{
		string content = VCProjectFile.GetConfigurationPropsContent("  <PropertyGroup Condition=\"'$(Platform)'=='x64'\" Label=\"Configuration\">\n  </PropertyGroup>\n");
		string fileName = VCProjectFile.GetSharedPropsFileName("UEConfiguration", content);

		Assert.AreEqual(fileName, VCProjectFile.GetSharedPropsFileName("UEConfiguration", content));
		Assert.AreNotEqual(fileName, VCProjectFile.GetSharedPropsFileName("UEConfiguration", content + " "));
		Assert.IsTrue(ConfigurationPropsFileNameRegex().IsMatch(fileName), fileName);
	}

	/// <summary>
	/// Checks that a shared props file is written again after the written set is cleared
	/// </summary>
	[TestMethod]
	public void SharedPropsFileIsWrittenAgainAfterClear()
	{
		FileReference file = FileReference.Combine(DirectoryReference.GetCurrentDirectory(), "UEConfiguration.0123456789ABCDEF.props");
		VCProjectFile.ClearWrittenSharedPropsFiles();

		Assert.IsTrue(VCProjectFile.TryAddWrittenSharedPropsFile(file));
		Assert.IsFalse(VCProjectFile.TryAddWrittenSharedPropsFile(file));

		VCProjectFile.ClearWrittenSharedPropsFiles();
		Assert.IsTrue(VCProjectFile.TryAddWrittenSharedPropsFile(file));
		VCProjectFile.ClearWrittenSharedPropsFiles();
	}

	/// <summary>
	/// Checks that only the generated configuration property sheets that the current generation did not write are deleted
	/// </summary>
	[TestMethod]
	public void UnwrittenConfigurationPropsFilesAreDeleted()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference directory = new(testDirectory.TemporaryDirectory);
		FileReference writtenFile = FileReference.Combine(directory, "UEConfiguration.0123456789ABCDEF.props");
		FileReference staleFile = FileReference.Combine(directory, "UEConfiguration.FEDCBA9876543210.props");
		FileReference commonFile = FileReference.Combine(directory, "UECommon.props");
		FileReference userFile = FileReference.Combine(directory, "UEConfiguration.User.props");
		FileReference.WriteAllText(writtenFile, String.Empty);
		FileReference.WriteAllText(staleFile, String.Empty);
		FileReference.WriteAllText(commonFile, String.Empty);
		FileReference.WriteAllText(userFile, String.Empty);

		VCProjectFile.ClearWrittenSharedPropsFiles();
		Assert.IsTrue(VCProjectFile.TryAddWrittenSharedPropsFile(writtenFile));
		VCProjectFile.DeleteUnwrittenConfigurationPropsFiles(NullLogger.Instance);
		VCProjectFile.ClearWrittenSharedPropsFiles();

		Assert.IsTrue(FileReference.Exists(writtenFile));
		Assert.IsFalse(FileReference.Exists(staleFile));
		Assert.IsTrue(FileReference.Exists(commonFile));
		Assert.IsTrue(FileReference.Exists(userFile));
	}

	/// <summary>
	/// Checks that the configuration props file keeps its property groups in order
	/// </summary>
	[TestMethod]
	public void ConfigurationPropsContentKeepsPropertyGroupsInOrder()
	{
		string groups = "  <PropertyGroup Label=\"Configuration\">\n    <A>1</A>\n  </PropertyGroup>\n  <PropertyGroup Label=\"Configuration\">\n    <A>2</A>\n  </PropertyGroup>\n";
		XElement project = GetRoot(VCProjectFile.GetConfigurationPropsContent(groups));

		Assert.AreEqual(s_msBuildNamespace + "Project", project.Name);
		Assert.IsTrue(project.Elements(s_msBuildNamespace + "PropertyGroup").Select(group => (string?)group.Element(s_msBuildNamespace + "A")).SequenceEqual(["1", "2"]));
	}

	/// <summary>
	/// Checks the rebuild and clean command lines that the standard sheet derives from the build command line
	/// </summary>
	[TestMethod]
	public void NMakeCommandLinesPropsDeriveStandardCommandLines()
	{
		XElement group = GetNMakeCommandLinesGroup(NMakeCommandLineKind.Standard);

		Assert.AreEqual("$(RebuildBatchScript)$(NMakeBuildCommandLine.Substring($(BuildBatchScript.Length)))", (string?)group.Element(s_msBuildNamespace + "NMakeReBuildCommandLine"));
		Assert.AreEqual("$(CleanBatchScript)$(NMakeBuildCommandLine.Substring($(BuildBatchScript.Length)))", (string?)group.Element(s_msBuildNamespace + "NMakeCleanCommandLine"));
	}

	/// <summary>
	/// Checks the rebuild and clean command lines that the test sheet derives from the build command line
	/// </summary>
	[TestMethod]
	public void NMakeCommandLinesPropsDeriveTestCommandLines()
	{
		XElement group = GetNMakeCommandLinesGroup(NMakeCommandLineKind.Test);

		Assert.AreEqual("$(NMakeBuildCommandLine) -RebuildTests", (string?)group.Element(s_msBuildNamespace + "NMakeReBuildCommandLine"));
		Assert.AreEqual("$(NMakeBuildCommandLine) -CleanTests", (string?)group.Element(s_msBuildNamespace + "NMakeCleanCommandLine"));
	}

	/// <summary>
	/// Checks that each derivable kind has its own sheet and that Literal has none
	/// </summary>
	[TestMethod]
	public void NMakeCommandLinesPropsFileNamesDifferPerKind()
	{
		Assert.AreNotEqual(VCProjectFileGenerator.GetNMakeCommandLinesPropsFileName(NMakeCommandLineKind.Standard), VCProjectFileGenerator.GetNMakeCommandLinesPropsFileName(NMakeCommandLineKind.Test));
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => VCProjectFileGenerator.GetNMakeCommandLinesPropsFileName(NMakeCommandLineKind.Literal));
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => VCProjectFileGenerator.GetNMakeCommandLinesPropsContent(NMakeCommandLineKind.Literal));
	}

	/// <summary>
	/// Checks that the conformance switches for IntelliSense are the same for MSVC and Clang targets, and include the conforming preprocessor
	/// </summary>
	[TestMethod]
	public void ConformanceSwitchesIgnoreCompiler()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		using SafeTestDirectory testSourceDirectory = SafeTestDirectory.CreateTestDirectory(Path.Combine(testRootDirectory.TemporaryDirectory, "Source"));
		using SafeTestFile testTargetTestFile = new(File.ReadAllText(Path.Combine(TestDirs.Stubs.FullName, "TargetStubs", "TestStubTests.Target.ubttest")), "TestStubTests.Target.cs", testSourceDirectory.TemporaryDirectory);
		using SafeTestFile testUprojectTestFile = TestDirs.CreateUniqueUproject(testRootDirectory.TemporaryDirectory);

		FileReference testUproject = new(testUprojectTestFile.TemporaryFile);
		RulesAssembly rulesAssembly = RulesCompiler.CreateTargetRulesAssembly(testUproject, "TestStubTests", false, false, false, null, false, new TestLogger());
		TargetRules CreateRules(WindowsCompiler compiler)
		{
			TargetRules rules = rulesAssembly.CreateTargetRules("TestStubTests", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, null, new TestLogger());
			rules.WindowsPlatform.Compiler = compiler;
			return rules;
		}

		string msvcSwitches = VCProjectFile.GetConformanceCompileArguments(CreateRules(WindowsCompiler.VisualStudio2022));
		Assert.IsTrue(msvcSwitches.Split(' ').Contains("/Zc:preprocessor"));
		Assert.AreEqual(msvcSwitches, VCProjectFile.GetConformanceCompileArguments(CreateRules(WindowsCompiler.Clang)));
	}

	/// <summary>
	/// Checks that the include filter of include paths, forced includes and header files uses the excluded include paths and the excluded file paths, and that the file filter uses the excluded file paths only
	/// </summary>
	[TestMethod]
	public void IncludeFilterUsesBothSettingsAndFileFilterUsesExcludedFilePathsOnly()
	{
		VCProjectFileSettings settings = new() { ExcludedIncludePaths = "ThirdParty/WebRTC", ExcludedFilePaths = " ThirdParty/Python3 ;" };
		DirectoryReference root = DirectoryReference.GetCurrentDirectory();
		DirectoryReference webRtcDir = DirectoryReference.Combine(root, "ThirdParty", "WebRTC", "Include");
		DirectoryReference pythonDir = DirectoryReference.Combine(root, "ThirdParty", "Python3");
		DirectoryReference otherDir = DirectoryReference.Combine(root, "ThirdParty", "Other");

		string[] includeList = VCProjectFile.GetExcludedIncludePaths(settings);
		Assert.IsTrue(VCProjectFile.IsPathFilteredOut(webRtcDir, includeList));
		Assert.IsTrue(VCProjectFile.IsPathFilteredOut(pythonDir, includeList));
		Assert.IsFalse(VCProjectFile.IsPathFilteredOut(otherDir, includeList));

		string[] fileList = VCProjectFile.GetExcludedFilePaths(settings);
		Assert.IsFalse(VCProjectFile.IsPathFilteredOut(webRtcDir, fileList));
		Assert.IsTrue(VCProjectFile.IsPathFilteredOut(pythonDir, fileList));
	}

	/// <summary>
	/// Checks that an excluded path entry of only whitespace filters nothing
	/// </summary>
	[TestMethod]
	public void ExcludedPathEntryOfOnlyWhitespaceFiltersNothing()
	{
		VCProjectFileSettings settings = new() { ExcludedIncludePaths = "ThirdParty/WebRTC; ;", ExcludedFilePaths = " " };
		DirectoryReference root = DirectoryReference.GetCurrentDirectory();
		DirectoryReference webRtcDir = DirectoryReference.Combine(root, "ThirdParty", "WebRTC");
		DirectoryReference otherDir = DirectoryReference.Combine(root, "ThirdParty", "Other");

		string[] includeList = VCProjectFile.GetExcludedIncludePaths(settings);
		Assert.IsTrue(VCProjectFile.IsPathFilteredOut(webRtcDir, includeList));
		Assert.IsFalse(VCProjectFile.IsPathFilteredOut(otherDir, includeList));

		Assert.IsFalse(VCProjectFile.IsPathFilteredOut(otherDir, VCProjectFile.GetExcludedFilePaths(settings)));
	}

	/// <summary>
	/// Checks that UECommon.props is written as the expected text for a Windows host with and without system include paths, and for other hosts
	/// </summary>
	[TestMethod]
	public void CommonPropsMatchExpectedText()
	{
		const string SystemIncludePaths = @"C:\Kits\Include;C:\R&D\$(Kit)\100%";
		Assert.AreEqual(GetCommonPropsText(VCProjectFileFormat.VisualStudio2026, @"    <DefaultSystemIncludePaths>C:\Kits\Include;C:\R&amp;D\%24(Kit)\100%25</DefaultSystemIncludePaths>"), VCProjectFileGenerator.GetCommonPropsContent(VCProjectFileFormat.VisualStudio2026, true, SystemIncludePaths));
		Assert.AreEqual(GetCommonPropsText(VCProjectFileFormat.VisualStudio2026), VCProjectFileGenerator.GetCommonPropsContent(VCProjectFileFormat.VisualStudio2026, true, null));
		Assert.AreEqual(GetCommonPropsText(VCProjectFileFormat.VisualStudio2026, "    <DefaultSystemIncludePaths />"), VCProjectFileGenerator.GetCommonPropsContent(VCProjectFileFormat.VisualStudio2026, false, SystemIncludePaths));
	}

	/// <summary>
	/// Checks that the UECommon.props that the Visual Studio workspace generator writes through WriteCommonPropsFile is the expected text for the formats Default, VisualStudio2022 and VisualStudio2026
	/// </summary>
	[TestMethod]
	public void WrittenCommonPropsMatchExpectedTextForDefaultVisualStudio2022AndVisualStudio2026()
	{
		const string SystemIncludePaths = @"C:\Kits\Include;C:\R&D\$(Kit)\100%";
		string systemIncludePathsLine = OperatingSystem.IsWindows() ? @"    <DefaultSystemIncludePaths>C:\Kits\Include;C:\R&amp;D\%24(Kit)\100%25</DefaultSystemIncludePaths>" : "    <DefaultSystemIncludePaths />";
		using SafeTestDirectory testDirectory = TestDirs.Create();
		foreach (VCProjectFileFormat format in Enum.GetValues<VCProjectFileFormat>())
		{
			DirectoryReference directory = DirectoryReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), format.ToString());
			VCProjectFileGenerator.WriteCommonPropsFile(directory, format, SystemIncludePaths, NullLogger.Instance);
			Assert.AreEqual(GetCommonPropsText(format, systemIncludePathsLine), FileReference.ReadAllText(FileReference.Combine(directory, "UECommon.props")), format.ToString());
		}
	}

	/// <summary>
	/// Checks that AutomationTool.csproj.References references the automation projects B and A in that order, and deletes the .dll, .dll.config and .pdb of each next to AutomationTool after a build
	/// </summary>
	[TestMethod]
	public void AutomationToolReferencesMatchExpectedText()
	{
		FileReference[] automationProjects = [FileReference.Combine(Unreal.EngineDirectory, "Platforms", "B", "B.Automation.csproj"), FileReference.Combine(Unreal.EngineSourceDirectory, "Programs", "A", "A.Automation.csproj")];
		DirectoryReference automationToolBinariesDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", "DotNET", "AutomationTool");
		string[] deleteLines = [.. automationProjects.SelectMany(project => new[] { ".dll", ".dll.config", ".pdb" }.Select(extension => $"    <Delete Files=\"{FileReference.Combine(automationToolBinariesDir, project.GetFileNameWithoutExtension() + extension).FullName}\" />"))];
		string[] lines =
		[
			"<?xml version=\"1.0\" encoding=\"utf-8\"?>",
			$"<Project xmlns=\"{MSBuildFile.Namespace}\" ToolsVersion=\"{VCProjectFileGenerator.GetProjectFileToolVersionString(VCProjectFileFormat.VisualStudio2026)}\" DefaultTargets=\"Build\">",
			"  <ItemGroup>",
			NativePath(@"    <ProjectReference Include=""..\..\..\Platforms\B\B.Automation.csproj"">"),
			"      <Private>false</Private>",
			"    </ProjectReference>",
			NativePath(@"    <ProjectReference Include=""..\A\A.Automation.csproj"">"),
			"      <Private>false</Private>",
			"    </ProjectReference>",
			"  </ItemGroup>",
			"  <Target Name=\"CleanUpStaleDlls\" AfterTargets=\"Build\">",
			.. deleteLines,
			"  </Target>",
			"</Project>",
			"",
		];
		Assert.AreEqual(String.Join(Environment.NewLine, lines), VCProjectFileGenerator.GetAutomationToolReferencesContent(VCProjectFileFormat.VisualStudio2026, automationProjects));
	}

	/// <summary>
	/// Checks that the filter path A, B appends the Filter items A and A, B in that order, that the same path again appends nothing, and that the path A, C then appends only A, C
	/// </summary>
	[TestMethod]
	public void EnsureFilterPathExistsAppendsFiltersAAndABOnceThenOnlyAC()
	{
		string pathAB = "A" + Path.DirectorySeparatorChar + "B";
		string pathAC = "A" + Path.DirectorySeparatorChar + "C";
		ProjectRootElement root = MSBuildFile.Create();
		ProjectItemGroupElement group = MSBuildFile.AppendItemGroup(root);
		HashSet<string> filterDirectories = [];

		Assert.IsTrue(VCProjectFile.EnsureFilterPathExists(pathAB, group, filterDirectories));
		string expectedAB = MSBuildFileTests.GetProjectText(["  <ItemGroup>", .. GetFilterLines("A"), .. GetFilterLines(pathAB), "  </ItemGroup>"]);
		Assert.AreEqual(expectedAB, MSBuildFile.Save(root));

		Assert.IsFalse(VCProjectFile.EnsureFilterPathExists(pathAB, group, filterDirectories));
		Assert.AreEqual(expectedAB, MSBuildFile.Save(root));

		Assert.IsTrue(VCProjectFile.EnsureFilterPathExists(pathAC, group, filterDirectories));
		Assert.AreEqual(MSBuildFileTests.GetProjectText(["  <ItemGroup>", .. GetFilterLines("A"), .. GetFilterLines(pathAB), .. GetFilterLines(pathAC), "  </ItemGroup>"]), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that a patch of a Development|Android group with the AndroidDebugTarget Pixel_7:1A2B3C:arm64, the LocalDebuggerWorkingDirectory C:\Work and stale commands writes the new commands in the new order after LocalDebuggerWorkingDirectory and keeps Pixel_7:1A2B3C:arm64
	/// </summary>
	[TestMethod]
	public void PatchVCUserFileKeepsAndroidDebugTargetPixel7WhenPostApkInstallCommandsChange()
	{
		const string WorkingDirectoryLine = @"    <LocalDebuggerWorkingDirectory>C:\Work</LocalDebuggerWorkingDirectory>";
		const string Pixel7DebugTargetLine = "    <AndroidDebugTarget>Pixel_7:1A2B3C:arm64</AndroidDebugTarget>";
		string currentText = MSBuildFileTests.GetProjectText(GetPropertyGroupLines(DevelopmentAndroidCondition, StalePostApkInstallCommandsLine, WorkingDirectoryLine, Pixel7DebugTargetLine, StaleLldbStartupCommandsLine));
		string newText = MSBuildFileTests.GetProjectText(GetAndroidPropertyGroupLines(DevelopmentAndroidCondition));

		(bool result, string patchedText) = PatchUserFile(currentText, newText, CreateAndroidUserFileSettings());

		Assert.IsTrue(result);
		Assert.AreEqual(GetPatchedUserFileText(GetPropertyGroupLines(DevelopmentAndroidCondition, WorkingDirectoryLine, LldbStartupCommandsLine, Pixel7DebugTargetLine, PostApkInstallCommandsLine)), patchedText);
	}

	/// <summary>
	/// Checks that an empty AndroidDebugTarget of the current file is written as a self-closing element after a patch of the stale commands of its group
	/// </summary>
	[TestMethod]
	public void PatchVCUserFileKeepsEmptyAndroidDebugTargetSelfClosingWhenStaleCommandsArePatched()
	{
		string currentText = MSBuildFileTests.GetProjectText(GetPropertyGroupLines(DevelopmentAndroidCondition, StaleLldbStartupCommandsLine, EmptyAndroidDebugTargetLine, StalePostApkInstallCommandsLine));
		string newText = MSBuildFileTests.GetProjectText(GetAndroidPropertyGroupLines(DevelopmentAndroidCondition));

		(bool result, string patchedText) = PatchUserFile(currentText, newText, CreateAndroidUserFileSettings());

		Assert.IsTrue(result);
		Assert.AreEqual(GetPatchedUserFileText(GetAndroidPropertyGroupLines(DevelopmentAndroidCondition)), patchedText);
	}

	/// <summary>
	/// Checks that a patch of the stale commands of a Development|Android group in an ISO-8859-1 file without a byte order mark keeps the AndroidDebugTarget Caf&#xE9;
	/// </summary>
	[TestMethod]
	public void PatchVCUserFileKeepsAndroidDebugTargetCafeOfIso88591FileWithoutByteOrderMark()
	{
		const string CafeDebugTargetLine = "    <AndroidDebugTarget>Caf\u00E9</AndroidDebugTarget>";
		string currentText = MSBuildFileTests.GetProjectText(GetPropertyGroupLines(DevelopmentAndroidCondition, StaleLldbStartupCommandsLine, CafeDebugTargetLine, StalePostApkInstallCommandsLine)).Replace("encoding=\"utf-8\"", "encoding=\"ISO-8859-1\"", StringComparison.Ordinal);
		using SafeTestDirectory testDirectory = TestDirs.Create();
		FileReference userFile = WriteUserFile(testDirectory, Encoding.Latin1.GetBytes(currentText));
		string newText = MSBuildFileTests.GetProjectText(GetAndroidPropertyGroupLines(DevelopmentAndroidCondition));

		bool result = VCProjectFile.PatchVCUserFile(userFile.FullName, newText, CreateAndroidUserFileSettings(), NullLogger.Instance);

		Assert.IsTrue(result);
		Assert.AreEqual(GetPatchedUserFileText(GetPropertyGroupLines(DevelopmentAndroidCondition, LldbStartupCommandsLine, CafeDebugTargetLine, PostApkInstallCommandsLine)), Encoding.UTF8.GetString(FileReference.ReadAllBytes(userFile)));
	}

	/// <summary>
	/// Checks that a patch appends the DebugGame|Android group of the new content after the last group of a current file that has none
	/// </summary>
	[TestMethod]
	public void PatchVCUserFileAppendsMissingDebugGameAndroidGroupAfterLastGroup()
	{
		string[] developmentLines = GetAndroidPropertyGroupLines(DevelopmentAndroidCondition);
		string[] otherLines = GetPropertyGroupLines("'$(Configuration)|$(Platform)'=='Development_Editor|x64'", "    <LocalDebuggerCommandArguments />", "    <DebuggerFlavor>WindowsLocalDebugger</DebuggerFlavor>");
		string[] debugGameLines = GetAndroidPropertyGroupLines(DebugGameAndroidCondition);
		string currentText = MSBuildFileTests.GetProjectText([.. developmentLines, .. otherLines]);
		string newText = MSBuildFileTests.GetProjectText([.. developmentLines, .. debugGameLines]);

		(bool result, string patchedText) = PatchUserFile(currentText, newText, CreateAndroidUserFileSettings());

		Assert.IsTrue(result);
		Assert.AreEqual(GetPatchedUserFileText([.. developmentLines, .. otherLines, .. debugGameLines]), patchedText);
	}

	/// <summary>
	/// Checks that a patch of a current file equal to the new content returns true and keeps the bytes of the file
	/// </summary>
	[TestMethod]
	public void PatchVCUserFileReturnsTrueAndKeepsBytesOfFileEqualToNewContent()
	{
		string newText = MSBuildFileTests.GetProjectText([.. GetAndroidPropertyGroupLines(DevelopmentAndroidCondition), .. GetAndroidPropertyGroupLines(DebugGameAndroidCondition)]);

		(bool result, string patchedText) = PatchUserFile(newText, newText, CreateAndroidUserFileSettings());

		Assert.IsTrue(result);
		Assert.AreEqual(newText, patchedText);
	}

	/// <summary>
	/// Checks that a patch of a current file whose root is in the namespace http://example.com/other returns false and keeps the bytes of the file
	/// </summary>
	[TestMethod]
	public void PatchVCUserFileReturnsFalseAndKeepsBytesOfRootInOtherNamespace()
	{
		string newText = MSBuildFileTests.GetProjectText(GetAndroidPropertyGroupLines(DevelopmentAndroidCondition));
		string currentText = MSBuildFileTests.GetProjectText(GetPropertyGroupLines(DevelopmentAndroidCondition, StaleLldbStartupCommandsLine)).Replace(MSBuildFile.Namespace, "http://example.com/other", StringComparison.Ordinal);

		(bool result, string patchedText) = PatchUserFile(currentText, newText, CreateAndroidUserFileSettings());

		Assert.IsFalse(result);
		Assert.AreEqual(currentText, patchedText);
	}

	/// <summary>
	/// Checks that new content without a patch property returns true and keeps a current file that is not XML
	/// </summary>
	[TestMethod]
	public void PatchVCUserFileWithoutPatchPropertyReturnsTrueAndKeepsFileThatIsNotXml()
	{
		const string CurrentText = "Not XML";
		string newText = MSBuildFileTests.GetProjectText(GetAndroidPropertyGroupLines(DevelopmentAndroidCondition));

		(bool result, string patchedText) = PatchUserFile(CurrentText, newText, new PlatformProjectGenerator.VisualStudioUserFileSettings());

		Assert.IsTrue(result);
		Assert.AreEqual(CurrentText, patchedText);
	}

	/// <summary>
	/// Checks that a patch property with a current file that is not XML throws a build exception that names the file
	/// </summary>
	[TestMethod]
	public void PatchVCUserFileThrowsParseErrorForFileThatIsNotXml()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		FileReference userFile = WriteUserFile(testDirectory, "Not XML");
		string newText = MSBuildFileTests.GetProjectText(GetAndroidPropertyGroupLines(DevelopmentAndroidCondition));

		BuildException exception = Assert.ThrowsExactly<BuildException>(() => VCProjectFile.PatchVCUserFile(userFile.FullName, newText, CreateAndroidUserFileSettings(), NullLogger.Instance));
		Assert.AreEqual($"Error while trying to parse XML file {userFile.FullName}.", exception.Message);
	}

	/// <summary>
	/// Writes a .vcxproj.user file in a test directory, patches it and reads it back
	/// </summary>
	/// <param name="currentText">Text of the existing file, written as UTF-8 without a byte order mark</param>
	/// <param name="newText">The generated text of the file</param>
	/// <param name="settings">The properties to patch</param>
	/// <returns>The return value of the patch, and the text of the file after it, with a byte order mark as U+FEFF</returns>
	private static (bool Result, string Text) PatchUserFile(string currentText, string newText, PlatformProjectGenerator.VisualStudioUserFileSettings settings)
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		FileReference userFile = WriteUserFile(testDirectory, currentText);
		bool result = VCProjectFile.PatchVCUserFile(userFile.FullName, newText, settings, NullLogger.Instance);
		return (result, Encoding.UTF8.GetString(FileReference.ReadAllBytes(userFile)));
	}

	/// <summary>
	/// Writes a .vcxproj.user file in a test directory
	/// </summary>
	/// <param name="testDirectory">The test directory</param>
	/// <param name="text">Text of the file, written as UTF-8 without a byte order mark</param>
	/// <returns>The file</returns>
	private static FileReference WriteUserFile(SafeTestDirectory testDirectory, string text) => WriteUserFile(testDirectory, new UTF8Encoding(false).GetBytes(text));

	/// <summary>
	/// Writes a .vcxproj.user file in a test directory
	/// </summary>
	/// <param name="testDirectory">The test directory</param>
	/// <param name="bytes">Bytes of the file</param>
	/// <returns>The file</returns>
	private static FileReference WriteUserFile(SafeTestDirectory testDirectory, byte[] bytes)
	{
		FileReference userFile = FileReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), "A.vcxproj.user");
		FileReference.WriteAllBytes(userFile, bytes);
		return userFile;
	}

	/// <summary>
	/// Gets the text of a patched .vcxproj.user file, which starts with a UTF-8 byte order mark and has no final line break
	/// </summary>
	/// <param name="lines">Lines inside the Project element</param>
	/// <returns>The text, with the byte order mark as U+FEFF</returns>
	private static string GetPatchedUserFileText(params string[] lines) => "\uFEFF" + MSBuildFileTests.GetProjectText(lines).TrimEnd();

	/// <summary>
	/// Creates user file settings with the properties that the Android project generator patches
	/// </summary>
	/// <returns>The settings</returns>
	private static PlatformProjectGenerator.VisualStudioUserFileSettings CreateAndroidUserFileSettings()
	{
		PlatformProjectGenerator.VisualStudioUserFileSettings settings = new();
		settings.PatchProperty("AndroidLldbStartupCommands");
		settings.PatchProperty("AndroidDebugTarget", true);
		settings.PatchProperty("AndroidPostApkInstallCommands");
		return settings;
	}

	/// <summary>
	/// Gets the lines of a property group of a .vcxproj.user file
	/// </summary>
	/// <param name="condition">The condition of the group</param>
	/// <param name="propertyLines">The lines of its properties</param>
	/// <returns>The lines</returns>
	private static string[] GetPropertyGroupLines(string condition, params string[] propertyLines) => [$"  <PropertyGroup Condition=\"{condition}\">", .. propertyLines, "  </PropertyGroup>"];

	/// <summary>
	/// Gets the lines of a property group with the Android properties in the form that the Android project generator writes
	/// </summary>
	/// <param name="condition">The condition of the group</param>
	/// <returns>The lines</returns>
	private static string[] GetAndroidPropertyGroupLines(string condition) => GetPropertyGroupLines(condition, LldbStartupCommandsLine, EmptyAndroidDebugTargetLine, PostApkInstallCommandsLine);

	/// <summary>
	/// Gets the lines of the Filter item of a directory in a .vcxproj.filters file
	/// </summary>
	/// <param name="directory">The directory</param>
	/// <returns>The lines</returns>
	private static string[] GetFilterLines(string directory) => [$"    <Filter Include=\"{directory}\">", $"      <UniqueIdentifier>{VCProjectFileGenerator.MakeSha256Guid(directory).ToString("B").ToUpperInvariant()}</UniqueIdentifier>", "    </Filter>"];

	/// <summary>
	/// Gets the property group of a command line sheet and checks its condition
	/// </summary>
	/// <param name="kind">The kind of sheet</param>
	/// <returns>The property group of the sheet</returns>
	private static XElement GetNMakeCommandLinesGroup(NMakeCommandLineKind kind)
	{
		XElement project = GetRoot(VCProjectFileGenerator.GetNMakeCommandLinesPropsContent(kind));
		XElement group = project.Elements(s_msBuildNamespace + "PropertyGroup").Single();
		Assert.AreEqual("$(NMakeBuildCommandLine.StartsWith('$(BuildBatchScript) '))", (string?)group.Attribute("Condition"));
		return group;
	}

	/// <summary>
	/// Gets the expected text of UECommon.props
	/// </summary>
	/// <param name="projectFileFormat">Visual Studio version of the project files</param>
	/// <param name="systemIncludePathsLines">The lines that set the default system include paths</param>
	/// <returns>The text of the file</returns>
	private static string GetCommonPropsText(VCProjectFileFormat projectFileFormat, params string[] systemIncludePathsLines)
	{
		static string PropertyLine(string name, string value) => value.Length > 0 ? $"    <{name}>{value}</{name}>" : $"    <{name} />";
		string platformToolsetLine = PropertyLine("PlatformToolset", VCProjectFileGenerator.GetProjectFilePlatformToolsetVersionString(projectFileFormat));
		string toolVersion = VCProjectFileGenerator.GetProjectFileToolVersionString(projectFileFormat);
		return MSBuildFileTests.GetProjectText([
			@"  <PropertyGroup Label=""Globals"">",
			@"    <Keyword>MakeFileProj</Keyword>",
			platformToolsetLine,
			PropertyLine("MinimumVisualStudioVersion", toolVersion),
			PropertyLine("VCProjectVersion", toolVersion),
			@"    <NMakeUseOemCodePage>true</NMakeUseOemCodePage>",
			@"    <TargetRuntime>Native</TargetRuntime>",
			@"  </PropertyGroup>",
			@"  <PropertyGroup Label=""Configuration"">",
			$"    <ConfigurationType>{PlatformProjectGenerator.DefaultPlatformConfigurationType}</ConfigurationType>",
			platformToolsetLine,
			@"  </PropertyGroup>",
			@"  <Import Project=""$(VCTargetsPath)\Microsoft.Cpp.Default.props"" />",
			@"  <Import Project=""$(VCTargetsPath)\Microsoft.Cpp.props"" />",
			@"  <PropertyGroup>",
			NativePath(@"    <BuildBatchScript>..\..\Build\BatchFiles\Build.bat</BuildBatchScript>"),
			NativePath(@"    <RebuildBatchScript>..\..\Build\BatchFiles\Rebuild.bat</RebuildBatchScript>"),
			NativePath(@"    <CleanBatchScript>..\..\Build\BatchFiles\Clean.bat</CleanBatchScript>"),
			@"    <NMakeBuildCommandLine>echo The selected platform/configuration is not valid for this target.</NMakeBuildCommandLine>",
			@"    <NMakeReBuildCommandLine>echo The selected platform/configuration is not valid for this target.</NMakeReBuildCommandLine>",
			@"    <NMakeCleanCommandLine>echo The selected platform/configuration is not valid for this target.</NMakeCleanCommandLine>",
			@"    <NMakeOutput>Invalid Output</NMakeOutput>",
			NativePath(@"    <OutDir>..\Build\Unused\</OutDir>"),
			NativePath(@"    <IntDir>..\Build\Unused\</IntDir>"),
			@"    <IncludePath />",
			@"    <ReferencePath />",
			@"    <LibraryPath />",
			@"    <LibraryWPath />",
			@"    <SourcePath />",
			@"    <ExcludePath />",
			.. systemIncludePathsLines,
			@"  </PropertyGroup>",
			@"  <ImportGroup Label=""PropertySheets"">",
			@"    <Import Project=""$(UserRootDir)\Microsoft.Cpp.$(Platform).user.props"" Condition=""exists('$(UserRootDir)\Microsoft.Cpp.$(Platform).user.props')"" Label=""LocalAppDataPlatform"" />",
			@"  </ImportGroup>"]);
	}

	/// <summary>
	/// Replaces the backslashes of a line with the directory separator of the host
	/// </summary>
	/// <param name="line">The line</param>
	/// <returns>The line with native directory separators</returns>
	private static string NativePath(string line) => line.Replace('\\', Path.DirectorySeparatorChar);

	/// <summary>
	/// Matches the file name of a configuration property sheet
	/// </summary>
	/// <returns>The regular expression</returns>
	[GeneratedRegex(@"^UEConfiguration\.[0-9A-F]{16}\.props$")]
	private static partial Regex ConfigurationPropsFileNameRegex();

	/// <summary>
	/// Parses XML content
	/// </summary>
	/// <param name="content">The XML content</param>
	/// <returns>The root element</returns>
	private static XElement GetRoot(string content)
	{
		XElement? root = XDocument.Parse(content).Root;
		Assert.IsNotNull(root);
		return root;
	}
}
