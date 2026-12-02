// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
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
	/// Checks that no AdditionalOptions override is written when the options equal the default
	/// </summary>
	[TestMethod]
	public void TestGetAdditionalOptionsOverrideIsEmptyForDefaultOptions()
	{
		string result = VCProjectFile.GetAdditionalOptionsOverride("Development_Editor|x64", "/std:c++20 /permissive-", "/std:c++20 /permissive-");
		Assert.AreEqual(String.Empty, result);
	}

	/// <summary>
	/// Checks that an AdditionalOptions override is conditioned on the configuration and the platform
	/// </summary>
	[TestMethod]
	public void TestGetAdditionalOptionsOverrideUsesConfigurationAndPlatformCondition()
	{
		string result = VCProjectFile.GetAdditionalOptionsOverride("Linux_Development|x64", "/std:c++20 ", "/std:c++20  /permissive-");
		string expected =
			"  <PropertyGroup Condition=\"'$(Configuration)|$(Platform)'=='Linux_Development|x64'\">" + Environment.NewLine +
			"    <AdditionalOptions>/std:c++20 </AdditionalOptions>" + Environment.NewLine +
			"  </PropertyGroup>" + Environment.NewLine;
		Assert.AreEqual(expected, result);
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
