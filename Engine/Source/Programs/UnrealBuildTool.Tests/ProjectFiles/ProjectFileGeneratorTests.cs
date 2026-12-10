// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the platform list of project file generation and for writing project files again after a clean
/// </summary>
[TestClass]
public class ProjectFileGeneratorTests
{
	/// <summary>
	/// Checks that no platforms are parsed without a setting or a -Platforms argument
	/// </summary>
	[TestMethod]
	public void ParseProjectPlatformsWithoutSettingOrArgument()
	{
		List<UnrealTargetPlatform> platforms = ProjectFileGenerator.ParseProjectPlatforms(null, ["-Game", "-Platform=Win64"], out List<string> invalidPlatformNames, out bool hasPlatformsArgument);

		Assert.AreEqual(0, platforms.Count);
		Assert.AreEqual(0, invalidPlatformNames.Count);
		Assert.IsFalse(hasPlatformsArgument);
	}

	/// <summary>
	/// Checks that the setting gives the platforms once each and skips names that are not platforms
	/// </summary>
	[TestMethod]
	public void ParseProjectPlatformsFromSetting()
	{
		List<UnrealTargetPlatform> platforms = ProjectFileGenerator.ParseProjectPlatforms(["Linux", "NotAPlatform", "Win64", "Linux"], [], out List<string> invalidPlatformNames, out bool hasPlatformsArgument);

		Assert.IsTrue(platforms.SequenceEqual([UnrealTargetPlatform.Linux, UnrealTargetPlatform.Win64]));
		Assert.AreEqual(0, invalidPlatformNames.Count);
		Assert.IsFalse(hasPlatformsArgument);
	}

	/// <summary>
	/// Checks that every -Platforms argument adds its platforms, in order and once each
	/// </summary>
	[TestMethod]
	public void ParseProjectPlatformsFromArguments()
	{
		List<UnrealTargetPlatform> platforms = ProjectFileGenerator.ParseProjectPlatforms(null, ["-Platforms=Win64+Linux", "-platforms=Win64", "-Game"], out List<string> invalidPlatformNames, out bool hasPlatformsArgument);

		Assert.IsTrue(platforms.SequenceEqual([UnrealTargetPlatform.Win64, UnrealTargetPlatform.Linux]));
		Assert.AreEqual(0, invalidPlatformNames.Count);
		Assert.IsTrue(hasPlatformsArgument);
	}

	/// <summary>
	/// Checks that the platforms of the arguments follow the platforms of the setting
	/// </summary>
	[TestMethod]
	public void ParseProjectPlatformsMergesSettingAndArguments()
	{
		List<UnrealTargetPlatform> platforms = ProjectFileGenerator.ParseProjectPlatforms(["Linux"], ["-Platforms=Win64+Linux"], out List<string> invalidPlatformNames, out bool hasPlatformsArgument);

		Assert.IsTrue(platforms.SequenceEqual([UnrealTargetPlatform.Linux, UnrealTargetPlatform.Win64]));
		Assert.AreEqual(0, invalidPlatformNames.Count);
		Assert.IsTrue(hasPlatformsArgument);
	}

	/// <summary>
	/// Checks that names in -Platforms arguments that are not platforms are reported
	/// </summary>
	[TestMethod]
	public void ParseProjectPlatformsReportsInvalidNames()
	{
		List<UnrealTargetPlatform> platforms = ProjectFileGenerator.ParseProjectPlatforms(null, ["-Platforms=Win64+NotAPlatform", "-Platforms=+Linux"], out List<string> invalidPlatformNames, out bool hasPlatformsArgument);

		Assert.IsTrue(platforms.SequenceEqual([UnrealTargetPlatform.Win64, UnrealTargetPlatform.Linux]));
		Assert.IsTrue(invalidPlatformNames.SequenceEqual(["NotAPlatform", ""]));
		Assert.IsTrue(hasPlatformsArgument);
	}

	/// <summary>
	/// Checks that a -Platforms argument with only invalid names still counts as a -Platforms argument
	/// </summary>
	[TestMethod]
	public void ParseProjectPlatformsInvalidNameStillAppendsSuffix()
	{
		List<UnrealTargetPlatform> platforms = ProjectFileGenerator.ParseProjectPlatforms(null, ["-Platforms=NotAPlatform"], out List<string> invalidPlatformNames, out bool hasPlatformsArgument);

		Assert.AreEqual(0, platforms.Count);
		Assert.IsTrue(invalidPlatformNames.SequenceEqual(["NotAPlatform"]));
		Assert.IsTrue(hasPlatformsArgument);
	}

	/// <summary>
	/// Checks that an empty -Platforms value is ignored and that a trailing separator adds no name
	/// </summary>
	[TestMethod]
	public void ParseProjectPlatformsIgnoresEmptyValueAndTrailingSeparator()
	{
		List<UnrealTargetPlatform> emptyPlatforms = ProjectFileGenerator.ParseProjectPlatforms(null, ["-Platforms="], out List<string> emptyInvalidNames, out bool emptyHasPlatformsArgument);

		Assert.AreEqual(0, emptyPlatforms.Count);
		Assert.AreEqual(0, emptyInvalidNames.Count);
		Assert.IsFalse(emptyHasPlatformsArgument);

		List<UnrealTargetPlatform> platforms = ProjectFileGenerator.ParseProjectPlatforms(null, ["-Platforms=Win64+"], out List<string> invalidPlatformNames, out bool hasPlatformsArgument);

		Assert.IsTrue(platforms.SequenceEqual([UnrealTargetPlatform.Win64]));
		Assert.AreEqual(0, invalidPlatformNames.Count);
		Assert.IsTrue(hasPlatformsArgument);
	}

	/// <summary>
	/// Checks that a file whose folder a clean deleted is written again with its folder, although the file hash cache recorded the same content
	/// </summary>
	[TestMethod]
	public async Task TestFileInCleanedFolderIsWrittenAgainAsync()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference root = new(testDirectory.TemporaryDirectory);
		DirectoryReference workspace = DirectoryReference.Combine(root, "Test.xcworkspace");
		FileItem settings = FileItem.GetItemByFileReference(FileReference.Combine(workspace, "xcshareddata", "WorkspaceSettings.xcsettings"));
		const string Contents = "<plist />";

		FileHashCache earlierRun = new(warnOnNoPartition: false, backupModifiedFiles: false);
		earlierRun.MountAll(root, NullLogger.Instance);
		await earlierRun.WriteFileIfChangedAsync(settings, Contents, NullLogger.Instance, allowAsync: false);
		await earlierRun.SaveAllAsync(NullLogger.Instance);
		settings.Directory.ResetCachedInfo();

		FileHashCache cleanRun = new(warnOnNoPartition: false, backupModifiedFiles: false);
		cleanRun.MountAll(root, NullLogger.Instance);
		Assert.IsTrue(settings.Exists);
		Assert.IsTrue(settings.Directory.Exists);
		DirectoryReference.Delete(workspace, true);
		ProjectFileGenerator.ResetCachedFileInfoAfterClean();
		await cleanRun.WriteFileIfChangedAsync(settings, Contents, NullLogger.Instance, allowAsync: false);

		Assert.IsTrue(FileReference.Exists(settings.Location));
	}

	/// <summary>
	/// Checks that a run with -Platforms writes the primary project location files only when one of them is missing
	/// </summary>
	[TestMethod]
	public void TestPrimaryProjectLocationWithPlatformSuffix()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference root = new(testDirectory.TemporaryDirectory);
		FileReference nameLocation = FileReference.Combine(root, "PrimaryProjectName.txt");
		FileReference pathLocation = FileReference.Combine(root, "PrimaryProjectPath.txt");

		Assert.IsTrue(ProjectFileGenerator.ShouldWritePrimaryProjectLocation(true, nameLocation, pathLocation));
		FileReference.WriteAllText(nameLocation, "UE");
		Assert.IsTrue(ProjectFileGenerator.ShouldWritePrimaryProjectLocation(true, nameLocation, pathLocation));
		FileReference.WriteAllText(pathLocation, "UE");
		Assert.IsFalse(ProjectFileGenerator.ShouldWritePrimaryProjectLocation(true, nameLocation, pathLocation));
		Assert.IsTrue(ProjectFileGenerator.ShouldWritePrimaryProjectLocation(false, nameLocation, pathLocation));
	}
}
