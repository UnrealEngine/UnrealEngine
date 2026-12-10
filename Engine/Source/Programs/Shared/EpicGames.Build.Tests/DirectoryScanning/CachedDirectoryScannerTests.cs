// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase.DirectoryScanning;

namespace EpicGames.Build.Tests.DirectoryScanning;

[TestClass]
public sealed class CachedDirectoryScannerTests
{
	public CachedDirectoryScannerTests()
	{
		_scanner = new(new CachedDirectoryScanner(CacheDirectory, NullLogger.Instance));
	}

	[TestInitialize]
	public void CreateTree()
	{
		AddFile("A/One.txt");
		AddFile("B/C/Two.txt");
		DirectoryReference.CreateDirectory(ExtraDirectory);
	}

	[TestCleanup]
	public void DeleteScratchDirectory()
	{
		try
		{
			DirectoryReference.Delete(_scratchDir, true);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			// A leaked temp directory is not worth failing a test over. Another process can briefly hold a new link open.
		}
	}

	[TestMethod]
	public void LaterRunReusesTheSavedResult()
	{
		AgeTree();
		Run();

		AssertFiles(Run(), "A/One.txt", "B/C/Two.txt");
		Assert.AreEqual(1, _scanner.ScanCount);
	}

	[TestMethod]
	public void AddedFileIsFound()
	{
		AgeTree();
		Run();
		AddFile("B/C/Three.txt");

		AssertFiles(Run(), "A/One.txt", "B/C/Three.txt", "B/C/Two.txt");
		Assert.AreEqual(2, _scanner.ScanCount);
	}

	[TestMethod]
	public void AddedDirectoryIsFound()
	{
		AgeTree();
		Run();
		AddFile("B/D/Three.txt");

		AssertFiles(Run(), "A/One.txt", "B/C/Two.txt", "B/D/Three.txt");
		Assert.AreEqual(2, _scanner.ScanCount);
	}

	[TestMethod]
	public void RemovedDirectoryIsNoLongerFound()
	{
		AgeTree();
		Run();
		DirectoryReference.Delete(DirectoryReference.Combine(RootDirectory, "B", "C"), true);

		AssertFiles(Run(), "A/One.txt");
		Assert.AreEqual(2, _scanner.ScanCount);
	}

	[TestMethod]
	public void RenamedFileIsFoundUnderItsNewName()
	{
		AgeTree();
		Run();
		FileReference.Move(GetFile("A/One.txt"), GetFile("A/Renamed.txt"));

		AssertFiles(Run(), "A/Renamed.txt", "B/C/Two.txt");
		Assert.AreEqual(2, _scanner.ScanCount);
	}

	[TestMethod]
	public void RewritingAFileDoesNotScanAgain()
	{
		AgeTree();
		Run();
		FileReference.WriteAllText(GetFile("A/One.txt"), "Changed");

		Run();
		Assert.AreEqual(1, _scanner.ScanCount);
	}

	[TestMethod]
	public void ResultIsNotSavedWhileADirectoryChangedTooRecently()
	{
		Run();
		Run();

		Assert.AreEqual(2, _scanner.ScanCount);
	}

	[TestMethod]
	public void CreatingAMissingDirectoryScansAgain()
	{
		_extraDirectory = DirectoryReference.Combine(RootDirectory, "..", "Extra", "Missing", "Deeper");
		AgeTree();
		Run();
		Run();
		Assert.AreEqual(1, _scanner.ScanCount);

		AddFile("../Extra/Missing/Deeper/Three.txt");
		AssertFiles(Run(), "../Extra/Missing/Deeper/Three.txt", "A/One.txt", "B/C/Two.txt");
		Assert.AreEqual(2, _scanner.ScanCount);
	}

	[TestMethod]
	public void ResultIsNotSavedForAScanOutsideItsBaseDirectory()
	{
		_extraDirectory = DirectoryReference.Combine(RootDirectory, "..", "Extra", "Found");
		AddFile("../Extra/Found/Three.txt");
		AgeTree();
		_scanner.Scan("Test", RootDirectory, Scan);
		ImmutableArray<FileReference> files = _scanner.Scan("Test", RootDirectory, Scan).GetSortedFiles();

		AssertFiles(files, "../Extra/Found/Three.txt", "A/One.txt", "B/C/Two.txt");
		Assert.AreEqual(2, _scanner.ScanCount);
		Assert.IsFalse(DirectoryReference.Exists(CacheDirectory) && DirectoryReference.EnumerateFiles(CacheDirectory).Any());
	}

	[TestMethod]
	public void ResultIsNotSavedWhenAListedDirectoryIsRemovedDuringTheScan()
	{
		_extraDirectory = DirectoryReference.Combine(RootDirectory, "..", "Extra", "Found");
		AddFile("../Extra/Found/Three.txt");
		AgeTree();
		_removeExtraDirectoryDuringScan = true;
		Run();
		_removeExtraDirectoryDuringScan = false;

		AssertFiles(Run(), "A/One.txt", "B/C/Two.txt");
		Assert.AreEqual(2, _scanner.ScanCount);
	}

	[TestMethod]
	public void SavedResultHasTheDirectoriesTheScanListed()
	{
		_extraDirectory = DirectoryReference.Combine(RootDirectory, "..", "Extra", "Missing", "Deeper");
		AgeTree();
		ImmutableArray<DirectoryReference> listedDirectories = RunScan().GetListedDirectories();
		ImmutableArray<DirectoryReference> savedDirectories = RunScan().GetListedDirectories();

		// The parent of the missing directory is checked before saving, but the scan didn't list it
		Assert.AreEqual(1, _scanner.ScanCount);
		CollectionAssert.AreEquivalent(listedDirectories, savedDirectories);
		CollectionAssert.DoesNotContain(savedDirectories, ExtraDirectory);
	}

	[TestMethod]
	[DataRow("")]
	[DataRow("{")]
	[DataRow("null")]
	[DataRow("""{"Version":1,"BaseDirectory":"$Base","Files":[]}""")]
	[DataRow("""{"Version":1,"BaseDirectory":"$Base","DirectoryWriteTimes":null,"Files":[]}""")]
	[DataRow("""{"Version":1,"BaseDirectory":"$Base","DirectoryWriteTimes":{},"Files":[null]}""")]
	[DataRow("""{"Version":1,"BaseDirectory":"$Base","DirectoryWriteTimes":{},"Files":["A\u0000B"]}""")]
	[DataRow("""{"Version":1,"BaseDirectory":"$Base","DirectoryWriteTimes":{"A\u0000B":0},"Files":[]}""")]
	[DataRow("""{"Version":1,"BaseDirectory":"$Base","DirectoryWriteTimes":{},"Files":["../Outside.txt"]}""")]
	[DataRow("""{"Version":2,"BaseDirectory":"$Base","DirectoryWriteTimes":{},"Files":[]}""")]
	[DataRow("""{"Version":1,"BaseDirectory":"$Other","DirectoryWriteTimes":{},"Files":[]}""")]
	public void UnusableFileIsIgnored(string contents)
	{
		AgeTree();
		Run();
		string otherDirectory = DirectoryReference.Combine(_scratchDir, "Other").FullName;
		contents = contents
			.Replace("$Base", JsonEncodedText.Encode(BaseDirectory.FullName).ToString(), StringComparison.Ordinal)
			.Replace("$Other", JsonEncodedText.Encode(otherDirectory).ToString(), StringComparison.Ordinal);
		FileReference.WriteAllText(DirectoryReference.EnumerateFiles(CacheDirectory).Single(), contents);

		AssertFiles(Run(), "A/One.txt", "B/C/Two.txt");
		Assert.AreEqual(2, _scanner.ScanCount);
	}

	[TestMethod]
	public void ScansWithDifferentNamesAreSavedSeparately()
	{
		AgeTree();
		Run();

		AssertFiles(Run("Other"), "A/One.txt", "B/C/Two.txt");
		Assert.AreEqual(2, _scanner.ScanCount);
		Run();
		Run("Other");
		Assert.AreEqual(2, _scanner.ScanCount);
	}

	[TestMethod]
	public void SavedFileDoesNotDependOnTheScanOrder()
	{
		AgeTree();
		Run();
		FileReference cacheFile = DirectoryReference.EnumerateFiles(CacheDirectory).Single();
		byte[] contents = FileReference.ReadAllBytes(cacheFile);
		FileReference.Delete(cacheFile);
		_reverseScanOrder = true;
		Run();

		CollectionAssert.AreEqual(contents, FileReference.ReadAllBytes(cacheFile));
	}

	[TestMethod]
	public void ResultIsNotSavedForAScanThroughALink()
	{
		DirectoryReference targetDirectory = DirectoryReference.Combine(_scratchDir, "Target");
		DirectoryReference.CreateDirectory(targetDirectory);
		CreateLink(DirectoryReference.Combine(RootDirectory, "Link"), targetDirectory);

		// The link's own write time can't be moved back, so every change counts as old enough to save, leaving only the
		// link check to stop the result being saved
		CountingDirectoryScanner scanner = new(new CachedDirectoryScanner(CacheDirectory, NullLogger.Instance, DateTime.MaxValue));
		scanner.Scan("Test", RootDirectory, Scan);
		scanner.Scan("Test", RootDirectory, Scan);

		Assert.AreEqual(2, scanner.ScanCount);
	}

	[TestMethod]
	public void ResultIsNotSavedOnWindowsForATreeReachedThroughALink()
	{
		DirectoryReference targetDirectory = DirectoryReference.Combine(_scratchDir, "Target");
		DirectoryReference.CreateDirectory(DirectoryReference.Combine(targetDirectory, "Tree", "A"));
		OldWriteTimes.SetTree(DirectoryReference.Combine(targetDirectory, "Tree"));
		DirectoryReference linkDirectory = DirectoryReference.Combine(_scratchDir, "Link");
		CreateLink(linkDirectory, targetDirectory);
		DirectoryReference baseDirectory = DirectoryReference.Combine(linkDirectory, "Tree");
		void Scan(DirectoryScan scan)
		{
			scan.AddListedDirectory(baseDirectory);
			scan.AddListedDirectory(DirectoryReference.Combine(baseDirectory, "A"));
		}

		_scanner.Scan("Test", baseDirectory, Scan);
		_scanner.Scan("Test", baseDirectory, Scan);

		// Windows finds a path's volume from its root, which a link above the tree can lead away from
		Assert.AreEqual(OperatingSystem.IsWindows() ? 2 : 1, _scanner.ScanCount);
	}

	private readonly DirectoryReference _scratchDir = new(Path.Combine(Path.GetTempPath(), $"CachedDirectoryScannerTests-{Guid.NewGuid():N}"));

	/// <summary>
	/// Directory that the scan searches, which holds the tree and the extra directory, since a scan that goes outside it
	/// isn't saved
	/// </summary>
	private DirectoryReference BaseDirectory => _scratchDir;

	private DirectoryReference RootDirectory => DirectoryReference.Combine(_scratchDir, "Root");

	/// <summary>
	/// Directory beside the tree, where the scan can be asked to look for a directory that doesn't exist
	/// </summary>
	private DirectoryReference ExtraDirectory => DirectoryReference.Combine(_scratchDir, "Extra");

	private DirectoryReference CacheDirectory => DirectoryReference.Combine(_scratchDir, "Cache");

	private DirectoryReference? _extraDirectory;

	private bool _reverseScanOrder;

	/// <summary>
	/// Whether the scan removes the extra directory once it has listed it, as another process could
	/// </summary>
	private bool _removeExtraDirectoryDuringScan;

	/// <summary>
	/// Scanner under test, counting the scans that had no saved result to reuse
	/// </summary>
	private readonly CountingDirectoryScanner _scanner;

	/// <summary>
	/// Runs the scan, reusing what an earlier run saved if it can, as a later process would
	/// </summary>
	private ImmutableArray<FileReference> Run(string name = "Test")
		=> RunScan(name).GetSortedFiles();

	/// <summary>
	/// Runs the scan, returning everything it reports
	/// </summary>
	private DirectoryScan RunScan(string name = "Test")
		=> _scanner.Scan(name, BaseDirectory, Scan);

	/// <summary>
	/// Finds every file in the tree, and in the extra directory if it exists
	/// </summary>
	private void Scan(DirectoryScan scan)
	{
		void ScanDirectory(DirectoryReference directory)
		{
			scan.AddListedDirectory(directory);
			if (DirectoryReference.Exists(directory))
			{
				foreach (FileReference file in DirectoryReference.EnumerateFiles(directory))
				{
					scan.AddFile(file);
				}
				IEnumerable<DirectoryReference> subDirectories = DirectoryReference.EnumerateDirectories(directory);
				foreach (DirectoryReference subDirectory in _reverseScanOrder ? subDirectories.Reverse() : subDirectories)
				{
					ScanDirectory(subDirectory);
				}
			}
		}
		ScanDirectory(RootDirectory);
		if (_extraDirectory is not null)
		{
			ScanDirectory(_extraDirectory);
			if (_removeExtraDirectoryDuringScan)
			{
				DirectoryReference.Delete(_extraDirectory, true);
			}
		}
	}

	private FileReference GetFile(string path) => FileReference.Combine(RootDirectory, path);

	private static void CreateLink(DirectoryReference link, DirectoryReference target)
	{
		try
		{
			Directory.CreateSymbolicLink(link.FullName, target.FullName);
		}
		catch (Exception ex) when (OperatingSystem.IsWindows() && ex is IOException or UnauthorizedAccessException)
		{
			// Windows only lets an elevated process or Developer Mode create a symbolic link, but anyone can create a junction.
			// The paths go in quoted environment variables, which the command shell expands once and doesn't act on, where
			// it would act on characters such as & and % in a command line.
			ProcessStartInfo startInfo = new("cmd.exe", "/c mklink /J \"%UE_TEST_LINK%\" \"%UE_TEST_TARGET%\"") { UseShellExecute = false };
			startInfo.Environment["UE_TEST_LINK"] = link.FullName;
			startInfo.Environment["UE_TEST_TARGET"] = target.FullName;
			using Process? mklink = Process.Start(startInfo);
			Assert.IsNotNull(mklink);
			mklink.WaitForExit();
			Assert.AreEqual(0, mklink.ExitCode);
		}
	}

	private void AddFile(string path)
	{
		FileReference file = GetFile(path);
		DirectoryReference.CreateDirectory(file.Directory);
		FileReference.WriteAllText(file, path);
	}

	/// <summary>
	/// Moves the write time of every directory in the tree, and of the extra directory, to before the test process
	/// started, as if nothing had changed since then
	/// </summary>
	private void AgeTree()
	{
		OldWriteTimes.SetTree(RootDirectory);
		OldWriteTimes.SetTree(ExtraDirectory);
	}

	private void AssertFiles(ImmutableArray<FileReference> files, params string[] expectedPaths)
	{
		List<FileReference> expectedFiles = [];
		foreach (string expectedPath in expectedPaths)
		{
			expectedFiles.Add(GetFile(expectedPath));
		}
		CollectionAssert.AreEqual(expectedFiles, files);
	}
}
