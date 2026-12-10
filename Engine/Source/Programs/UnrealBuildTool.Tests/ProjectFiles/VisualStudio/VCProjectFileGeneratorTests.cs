// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the solution formats that the Visual Studio generator writes
/// </summary>
[TestClass]
public class VCProjectFileGeneratorTests
{
	/// <summary>
	/// Checks that a .sln is always written for Visual Studio 2022
	/// </summary>
	[TestMethod]
	public void TestShouldWriteSlnForVisualStudio2022()
	{
		Assert.IsTrue(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.VisualStudio2022, writeOnlySlnxForVisualStudio2026: false));
		Assert.IsTrue(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.VisualStudio2022, writeOnlySlnxForVisualStudio2026: true));
	}

	/// <summary>
	/// Checks that -SlnxOnly stops the .sln for Visual Studio 2026
	/// </summary>
	[TestMethod]
	public void TestShouldWriteSlnForVisualStudio2026()
	{
		Assert.IsTrue(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.VisualStudio2026, writeOnlySlnxForVisualStudio2026: false));
		Assert.IsFalse(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.VisualStudio2026, writeOnlySlnxForVisualStudio2026: true));
	}

	/// <summary>
	/// Checks that a .sln is always written for an unresolved format
	/// </summary>
	[TestMethod]
	public void TestShouldWriteSlnForUnresolvedFormat()
	{
		Assert.IsTrue(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.Default, writeOnlySlnxForVisualStudio2026: false));
		Assert.IsTrue(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.Default, writeOnlySlnxForVisualStudio2026: true));
	}

	/// <summary>
	/// Checks that -SlnxOnly sets WriteOnlySlnxForVisualStudio2026
	/// </summary>
	[TestMethod]
	public void TestSlnxOnlyCommandLineOption()
	{
		VCProjectFileSettings settings = new();
		new CommandLineArguments([]).ApplyTo(settings);
		Assert.IsFalse(settings.WriteOnlySlnxForVisualStudio2026);

		CommandLineArguments arguments = new(["-SlnxOnly"]);
		arguments.ApplyTo(settings);
		Assert.IsTrue(settings.WriteOnlySlnxForVisualStudio2026);
		Assert.IsFalse(arguments.GetUnusedArguments().Any());
	}

	/// <summary>
	/// Checks that only a prefix followed by platform names, sorted and once each as -Platforms writes them, counts as a platform suffix
	/// </summary>
	[TestMethod]
	public void TestHasPlatformSuffix()
	{
		Assert.IsTrue(VCProjectFileGenerator.HasPlatformSuffix("UE_Win64", "UE_", s_platformNames));
		Assert.IsTrue(VCProjectFileGenerator.HasPlatformSuffix("UE_LinuxArm64Win64", "UE_", s_platformNames));
		Assert.IsTrue(VCProjectFileGenerator.HasPlatformSuffix("UE_LinuxLinuxArm64", "UE_", s_platformNames));
		Assert.IsFalse(VCProjectFileGenerator.HasPlatformSuffix("UE_", "UE_", s_platformNames));
		Assert.IsFalse(VCProjectFileGenerator.HasPlatformSuffix("UE_Mine", "UE_", s_platformNames));
		Assert.IsFalse(VCProjectFileGenerator.HasPlatformSuffix("UE_Win64Old", "UE_", s_platformNames));
		Assert.IsFalse(VCProjectFileGenerator.HasPlatformSuffix("UE_Win64Linux", "UE_", s_platformNames));
		Assert.IsFalse(VCProjectFileGenerator.HasPlatformSuffix("UE_Win64Win64", "UE_", s_platformNames));
		Assert.IsFalse(VCProjectFileGenerator.HasPlatformSuffix("Lyra_Win64", "UE_", s_platformNames));
	}

	/// <summary>
	/// Checks that the solutions with a platform suffix and the project file folders of those solutions are deleted, and nothing else
	/// </summary>
	[TestMethod]
	public void TestDeletePlatformSuffixedProjectFiles()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference root = new(testDirectory.TemporaryDirectory);
		string[] deletedFiles = ["UE_Win64.sln", "UE_Win64.slnx", "UE_LinuxWin64.sln", "DotNet_UE_Mac.slnx", "Automation_UE_Win64.sln"];
		string[] keptFiles = ["UE.sln", "UE_Mine.sln", "UE_Win64Linux.sln", "UE_Win64.sln.DotSettings.user", "Lyra_Win64.sln"];
		foreach (string file in deletedFiles.Concat(keptFiles))
		{
			FileReference.WriteAllText(FileReference.Combine(root, file), file);
		}
		DirectoryReference intermediateProjectFiles = DirectoryReference.Combine(root, "Intermediate", "ProjectFiles");
		string[] deletedFolders = ["ProjectFilesWin64", "ProjectFilesLinuxWin64", "ProjectFilesMac"];
		string[] keptFolders = ["ProjectFiles", "ProjectFilesBackup", "ProjectFilesLinux"];
		foreach (string folder in deletedFolders.Concat(keptFolders))
		{
			DirectoryReference.CreateDirectory(DirectoryReference.Combine(root, "Intermediate", folder));
		}

		VCProjectFileGenerator.DeletePlatformSuffixedProjectFiles(root, "UE", intermediateProjectFiles, s_platformNames, NullLogger.Instance);

		Assert.IsFalse(deletedFiles.Any(x => FileReference.Exists(FileReference.Combine(root, x))));
		Assert.IsTrue(keptFiles.All(x => FileReference.Exists(FileReference.Combine(root, x))));
		Assert.IsFalse(deletedFolders.Any(x => DirectoryReference.Exists(DirectoryReference.Combine(root, "Intermediate", x))));
		Assert.IsTrue(keptFolders.All(x => DirectoryReference.Exists(DirectoryReference.Combine(root, "Intermediate", x))));
	}

	private static readonly string[] s_platformNames = ["Linux", "LinuxArm64", "Mac", "Win64"];
}
