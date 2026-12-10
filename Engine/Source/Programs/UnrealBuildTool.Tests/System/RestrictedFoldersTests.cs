// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for finding the restricted folders in a path
/// </summary>
[TestClass]
public class RestrictedFoldersTests
{
	/// <summary>
	/// Base directory of the paths the tests check, itself in a restricted folder
	/// </summary>
	static readonly DirectoryReference s_baseDirectory = DirectoryReference.Combine(DirectoryReference.GetCurrentDirectory(), "NoRedist", "Base");

	/// <summary>
	/// Checks that a restricted folder named in another case is found on every file system
	/// </summary>
	[TestMethod]
	public void TestFindRestrictedFoldersIgnoresCase()
	{
		DirectoryReference directory = DirectoryReference.Combine(s_baseDirectory, "Plugins", "notforlicensees", "MyPlugin");
		Assert.IsTrue(RestrictedFolders.FindRestrictedFolders(s_baseDirectory, directory).SequenceEqual([RestrictedFolder.NotForLicensees]));
	}

	/// <summary>
	/// Checks that only whole folder names under the base directory match
	/// </summary>
	[TestMethod]
	public void TestFindRestrictedFoldersMatchesWholeNamesUnderTheBase()
	{
		DirectoryReference directory = DirectoryReference.Combine(s_baseDirectory, "NotForLicenseesExtras", "Source");
		Assert.AreEqual(0, RestrictedFolders.FindRestrictedFolders(s_baseDirectory, directory).Count);
	}
}
