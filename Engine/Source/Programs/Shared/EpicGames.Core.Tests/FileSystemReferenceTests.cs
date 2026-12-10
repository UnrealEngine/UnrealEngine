// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests;

/// <summary>
/// Tests for the case handling of FileSystemReference
/// </summary>
[TestClass]
public class FileSystemReferenceTests
{
	/// <summary>
	/// Deletes the directory each test works in
	/// </summary>
	[TestCleanup]
	public void RemoveTempDir()
	{
		if (DirectoryReference.Exists(_tempDir))
		{
			DirectoryReference.Delete(_tempDir, true);
		}
	}

	/// <summary>
	/// Checks that whole folder names in another case are found when ignoring case, on every file system
	/// </summary>
	[TestMethod]
	public void ContainsNameIgnoringCase_NameInOtherCase_Matches()
	{
		FileReference file = FileReference.Combine(_tempDir, "Source", "Public", "File.h");
		int offset = _tempDir.FullName.Length;

		Assert.IsTrue(file.ContainsNameIgnoringCase("public", offset));
		Assert.IsTrue(file.ContainsNameIgnoringCase(Path.Join("source", "PUBLIC"), offset));
		Assert.IsFalse(file.ContainsNameIgnoringCase("pub", offset));
		Assert.IsTrue(file.ContainsAnyNamesIgnoringCase(["intermediate", "public"], _tempDir));
		Assert.IsFalse(file.ContainsAnyNamesIgnoringCase(["public"], DirectoryReference.Combine(_tempDir, "Other")));
	}

	/// <summary>
	/// Directory each test works in
	/// </summary>
	private readonly DirectoryReference _tempDir = FileUtilsTest.CreateTempDir();
}
