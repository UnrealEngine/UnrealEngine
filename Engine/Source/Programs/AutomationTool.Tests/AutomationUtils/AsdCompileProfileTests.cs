// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.AutomationUtils;

[TestClass]
public class AsdCompileProfileTests
{
	const string CentralProfiles = "{ \"Profiles\": { \"Local\": { \"LocalAdapter\": true }, \"Nightly\": {}, \"All\": {} } }";
	const string ProjectProfiles = "{ \"Profiles\": { \"FortniteMinimal\": {} } }";

	DirectoryReference _directory = null!;
	FileReference _centralFile = null!;
	FileReference _projectFile = null!;

	[TestInitialize]
	public void Initialize()
	{
		_directory = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"AsdCompileProfile-{Guid.NewGuid():N}"));
		DirectoryReference.CreateDirectory(_directory);
		_centralFile = FileReference.Combine(_directory, "Central", "ASDCompileProfiles.json");
		_projectFile = FileReference.Combine(_directory, "Project", "ASDCompileProfiles.json");
		WriteFile(_centralFile, CentralProfiles);
		WriteFile(_projectFile, ProjectProfiles);
	}

	[TestCleanup]
	public void Cleanup()
	{
		Directory.Delete(_directory.FullName, recursive: true);
	}

	static void WriteFile(FileReference file, string contents)
	{
		DirectoryReference.CreateDirectory(file.Directory);
		File.WriteAllText(file.FullName, contents);
	}

	[TestMethod]
	public void CentralProfileWithoutProjectFileSelectsCentralFile()
	{
		Assert.AreEqual(_centralFile, AsdToolUtils.ResolveCompileProfileFile("Nightly", _centralFile, null));
	}

	[TestMethod]
	public void ProjectProfileSelectsProjectFile()
	{
		Assert.AreEqual(_projectFile, AsdToolUtils.ResolveCompileProfileFile("FortniteMinimal", _centralFile, _projectFile));
	}

	[TestMethod]
	public void CentralProfileWithProjectFileSelectsCentralFile()
	{
		Assert.AreEqual(_centralFile, AsdToolUtils.ResolveCompileProfileFile("All", _centralFile, _projectFile));
	}

	[TestMethod]
	public void ProfileNamesIgnoreCase()
	{
		Assert.AreEqual(_centralFile, AsdToolUtils.ResolveCompileProfileFile("nightly", _centralFile, _projectFile));
		Assert.AreEqual(_projectFile, AsdToolUtils.ResolveCompileProfileFile("fortniteminimal", _centralFile, _projectFile));
	}

	[TestMethod]
	[DataRow("Nightly", "Nightly")]
	[DataRow("Nightly", "FortniteMinimal")]
	[DataRow("nightly", "All")]
	public void ProjectFileCannotRedefineCentralProfile(string redefinedName, string requestedName)
	{
		WriteFile(_projectFile, $"{{ \"Profiles\": {{ \"FortniteMinimal\": {{}}, \"{redefinedName}\": {{}} }} }}");

		AutomationException error = Assert.ThrowsExactly<AutomationException>(
			() => AsdToolUtils.ResolveCompileProfileFile(requestedName, _centralFile, _projectFile));
		StringAssert.Contains(error.Message, "redefines central profile");
		StringAssert.Contains(error.Message, redefinedName);
	}

	[TestMethod]
	[DataRow("{ \"Profiles\": { \"Nightly\": {}, \"Nightly\": {} } }")]
	[DataRow("{ \"Profiles\": { \"Nightly\": {}, \"NIGHTLY\": {} } }")]
	public void DuplicateNameInCentralFileFails(string contents)
	{
		WriteFile(_centralFile, contents);

		AutomationException error = Assert.ThrowsExactly<AutomationException>(
			() => AsdToolUtils.ResolveCompileProfileFile("Nightly", _centralFile, null));
		StringAssert.Contains(error.Message, "more than once");
	}

	[TestMethod]
	public void DuplicateNameInProjectFileFails()
	{
		WriteFile(_projectFile, "{ \"Profiles\": { \"FortniteMinimal\": {}, \"FortniteMinimal\": {} } }");

		AutomationException error = Assert.ThrowsExactly<AutomationException>(
			() => AsdToolUtils.ResolveCompileProfileFile("Nightly", _centralFile, _projectFile));
		StringAssert.Contains(error.Message, "more than once");
	}

	[TestMethod]
	public void UnknownProfileListsNamesFromBothFiles()
	{
		AutomationException error = Assert.ThrowsExactly<AutomationException>(
			() => AsdToolUtils.ResolveCompileProfileFile("Standard", _centralFile, _projectFile));
		StringAssert.Contains(error.Message, "'Standard' not found");
		StringAssert.Contains(error.Message, "Nightly");
		StringAssert.Contains(error.Message, "FortniteMinimal");
	}

	[TestMethod]
	[DataRow(null)]
	[DataRow("")]
	[DataRow(" ")]
	public void MissingProfileNameFails(string? profile)
	{
		AutomationException error = Assert.ThrowsExactly<AutomationException>(
			() => AsdToolUtils.ResolveCompileProfileFile(profile, _centralFile, _projectFile));
		StringAssert.Contains(error.Message, "name is required");
		StringAssert.Contains(error.Message, "FortniteMinimal");
	}

	[TestMethod]
	public void MissingCentralFileFails()
	{
		File.Delete(_centralFile.FullName);

		Assert.ThrowsExactly<AutomationException>(() => AsdToolUtils.ResolveCompileProfileFile("Nightly", _centralFile, null));
	}

	[TestMethod]
	public void MissingProjectFileFails()
	{
		File.Delete(_projectFile.FullName);

		Assert.ThrowsExactly<AutomationException>(() => AsdToolUtils.ResolveCompileProfileFile("Nightly", _centralFile, _projectFile));
	}

	[TestMethod]
	[DataRow("")]
	[DataRow("{")]
	[DataRow("[]")]
	[DataRow("{}")]
	[DataRow("{ \"Profiles\": [] }")]
	[DataRow("{ \"Profiles\": {} }")]
	[DataRow("{ \"Profiles\": { \"Nightly\": null } }")]
	[DataRow("{ \"Profiles\": { \"Nightly\": {} }, \"profiles\": { \"All\": {} } }")]
	[DataRow("{\n\t// Engine-wide profiles.\n\t\"Profiles\": { \"Nightly\": {} }\n}")]
	[DataRow("{ \"Profiles\": { \"Nightly\": {}, } }")]
	[DataRow("{ \"DefaultProfile\": \"Nightly\", \"Profiles\": { \"Nightly\": {} } }")]
	[DataRow("{ \"defaultprofile\": \"\", \"Profiles\": { \"Nightly\": {} } }")]
	public void InvalidCentralFileFails(string contents)
	{
		WriteFile(_centralFile, contents);

		Assert.ThrowsExactly<AutomationException>(() => AsdToolUtils.ResolveCompileProfileFile("Nightly", _centralFile, null));
	}

	[TestMethod]
	public void ProjectFileWithDefaultProfileFails()
	{
		// ASDTool rejects a DefaultProfile that names a profile outside the file, even with -Profile= set.
		WriteFile(_projectFile, "{ \"DefaultProfile\": \"Nightly\", \"Profiles\": { \"FortniteMinimal\": {} } }");

		AutomationException error = Assert.ThrowsExactly<AutomationException>(
			() => AsdToolUtils.ResolveCompileProfileFile("FortniteMinimal", _centralFile, _projectFile));
		StringAssert.Contains(error.Message, "DefaultProfile");
	}

	[TestMethod]
	public void ProfilesKeyIgnoresCase()
	{
		WriteFile(_centralFile, "{ \"profiles\": { \"Nightly\": {} } }");

		Assert.AreEqual(_centralFile, AsdToolUtils.ResolveCompileProfileFile("Nightly", _centralFile, null));
	}

	[TestMethod]
	[DataRow("Nightly")]
	[DataRow("FortniteMinimal")]
	public void DisabledProfileFails(string disabledName)
	{
		WriteFile(_centralFile, "{ \"Profiles\": { \"Nightly\": { \"Enabled\": false }, \"All\": {} } }");
		WriteFile(_projectFile, "{ \"Profiles\": { \"FortniteMinimal\": { \"enabled\": false } } }");

		AutomationException error = Assert.ThrowsExactly<AutomationException>(
			() => AsdToolUtils.ResolveCompileProfileFile(disabledName, _centralFile, _projectFile));
		StringAssert.Contains(error.Message, "disabled");

		// Other names in the same files still resolve.
		Assert.AreEqual(_centralFile, AsdToolUtils.ResolveCompileProfileFile("All", _centralFile, _projectFile));
	}

	[TestMethod]
	public void PathsWithSpacesResolve()
	{
		FileReference centralFile = FileReference.Combine(_directory, "Auto SDK", "ASD Compile Profiles.json");
		FileReference projectFile = FileReference.Combine(_directory, "My Project", "ASD Compile Profiles.json");
		WriteFile(centralFile, CentralProfiles);
		WriteFile(projectFile, ProjectProfiles);

		Assert.AreEqual(projectFile, AsdToolUtils.ResolveCompileProfileFile("FortniteMinimal", centralFile, projectFile));
	}

	[TestMethod]
	public void CentralFileComesFromSdksRoot()
	{
		FileReference sdkCentralFile = FileReference.Combine(_directory, "AutoSDK", "HostWin64", "Win64", "ASD", "CompileProfiles", "ASDCompileProfiles.json");
		WriteFile(sdkCentralFile, CentralProfiles);

		string? previousSdksRoot = Environment.GetEnvironmentVariable("UE_SDKS_ROOT");
		try
		{
			Environment.SetEnvironmentVariable("UE_SDKS_ROOT", DirectoryReference.Combine(_directory, "AutoSDK").FullName);
			Assert.AreEqual(sdkCentralFile, AsdToolUtils.GetCentralCompileProfileFile());

			// CompilePsdbs resolves the profile before anything launches ASDTool.
			AutomationException error = Assert.ThrowsExactly<AutomationException>(() => AsdToolUtils.CompilePsdbs(
				FileReference.Combine(_directory, "Project", "Project.uproject"),
				"Windows",
				"Project-Win64-Test.exe",
				"Build-1",
				"Standard",
				pluginDirOverride: _directory,
				projectProfileFile: _projectFile));
			StringAssert.Contains(error.Message, "'Standard' not found");

			Environment.SetEnvironmentVariable("UE_SDKS_ROOT", DirectoryReference.Combine(_directory, "EmptySDK").FullName);
			error = Assert.ThrowsExactly<AutomationException>(() => AsdToolUtils.GetCentralCompileProfileFile());
			StringAssert.Contains(error.Message, "CompileProfiles");
		}
		finally
		{
			Environment.SetEnvironmentVariable("UE_SDKS_ROOT", previousSdksRoot);
		}
	}
}
