// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase.DirectoryScanning;

namespace EpicGames.Build.Tests.DirectoryScanning;

[TestClass]
public sealed class DirectoryScanTests
{
	[TestMethod]
	public void FilesAreSortedByPath()
	{
		DirectoryScan scan = new();
		scan.AddFile(GetFile("B", "One.txt"));
		scan.AddFile(GetFile("A", "Two.txt"));
		scan.AddFile(GetFile("A", "One.txt"));

		CollectionAssert.AreEqual(
			new[] { GetFile("A", "One.txt"), GetFile("A", "Two.txt"), GetFile("B", "One.txt") },
			scan.GetSortedFiles());
	}

	[TestMethod]
	public void DirectoryListedTwiceIsRecordedOnce()
	{
		DirectoryScan scan = new();
		scan.AddListedDirectory(GetDirectory("A"));
		scan.AddListedDirectory(GetDirectory("B"));
		scan.AddListedDirectory(GetDirectory("A"));

		CollectionAssert.AreEquivalent(new[] { GetDirectory("A"), GetDirectory("B") }, scan.GetListedDirectories());
	}

	private static DirectoryReference GetDirectory(string name) => DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), name);

	private static FileReference GetFile(string directory, string name) => FileReference.Combine(GetDirectory(directory), name);
}
