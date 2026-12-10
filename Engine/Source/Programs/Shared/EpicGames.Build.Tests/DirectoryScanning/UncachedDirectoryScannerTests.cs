// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase.DirectoryScanning;

namespace EpicGames.Build.Tests.DirectoryScanning;

[TestClass]
public sealed class UncachedDirectoryScannerTests
{
	[TestMethod]
	public void EveryScanRunsInFull()
	{
		DirectoryReference baseDirectory = new(Path.GetTempPath());
		FileReference first = FileReference.Combine(baseDirectory, "A.txt");
		FileReference second = FileReference.Combine(baseDirectory, "B.txt");
		void Scan(DirectoryScan scan)
		{
			scan.AddListedDirectory(baseDirectory);
			scan.AddFile(second);
			scan.AddFile(first);
		}

		CountingDirectoryScanner scanner = new(new UncachedDirectoryScanner());
		scanner.Scan("Test", baseDirectory, Scan);

		CollectionAssert.AreEqual(new[] { first, second }, scanner.Scan("Test", baseDirectory, Scan).GetSortedFiles());
		Assert.AreEqual(2, scanner.ScanCount);
	}
}
