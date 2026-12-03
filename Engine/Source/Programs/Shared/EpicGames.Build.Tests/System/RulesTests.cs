// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using EpicGames.Build.Tests.DirectoryScanning;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildBase.DirectoryScanning;

namespace EpicGames.Build.Tests;

[TestClass]
public sealed class RulesTests
{
	[TestInitialize]
	public void CreateTree()
	{
		foreach (string path in s_treeFiles)
		{
			FileReference file = FileReference.Combine(RootDirectory, path);
			DirectoryReference.CreateDirectory(file.Directory);
			FileReference.WriteAllText(file, "");
		}
		OldWriteTimes.SetTree(RootDirectory);
	}

	[TestCleanup]
	public void DeleteScratchDirectory()
	{
		Rules.InvalidateRulesFileCache(_scratchDir.FullName);
		try
		{
			DirectoryReference.Delete(_scratchDir, true);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			// A leaked temp directory is not worth failing a test over
		}
	}

	[TestMethod]
	public void SearchFindsTheRulesFilesItShould()
	{
		Rules.PopulateWithoutSaving([RootDirectory]);

		AssertFoundFiles();
	}

	[TestMethod]
	public void SavedSearchFindsTheSameFiles()
	{
		CountingDirectoryScanner scanner = new(new CachedDirectoryScanner(CacheDirectory, NullLogger.Instance));
		Rules.Populate([RootDirectory], scanner);
		Rules.InvalidateRulesFileCache(RootDirectory.FullName);
		Rules.Populate([RootDirectory], scanner);

		Assert.AreEqual(1, scanner.ScanCount);
		AssertFoundFiles();
	}

	[TestMethod]
	public void SearchesTogetherAreEachSaved()
	{
		List<DirectoryReference> directories =
		[
			DirectoryReference.Combine(RootDirectory, "Runtime"),
			DirectoryReference.Combine(RootDirectory, "Programs"),
			DirectoryReference.Combine(RootDirectory, "Plugins"),
		];
		CountingDirectoryScanner scanner = new(new CachedDirectoryScanner(CacheDirectory, NullLogger.Instance));
		Rules.Populate(directories, scanner);
		Rules.InvalidateRulesFileCache(RootDirectory.FullName);
		Rules.Populate(directories, scanner);

		Assert.AreEqual(3, scanner.ScanCount);
		AssertFoundFiles();
	}

	[TestMethod]
	public void DirectoryAnEarlierSearchCoveredKeepsItsFiles()
	{
		DirectoryReference pluginSourceDirectory = DirectoryReference.Combine(RootDirectory, "Plugins", "P", "Source");
		Rules.PopulateWithoutSaving([pluginSourceDirectory]);

		// The later search lists the plugin's Source folder again and sees this file, but the folder keeps what the earlier
		// search found in it
		AddFile("Plugins/P/Source/Added.Build.cs");
		Rules.Populate([RootDirectory], new CachedDirectoryScanner(CacheDirectory, NullLogger.Instance));

		AssertFoundFiles();
	}

	[TestMethod]
	public void SavedSearchCoversTheDirectoriesItListed()
	{
		CountingDirectoryScanner scanner = new(new CachedDirectoryScanner(CacheDirectory, NullLogger.Instance));
		Rules.Populate([RootDirectory], scanner);
		Rules.InvalidateRulesFileCache(RootDirectory.FullName);
		Rules.Populate([RootDirectory], scanner);
		Assert.AreEqual(1, scanner.ScanCount);

		// The saved search covered the plugin's Source folder but not its Tests folder, so only the Tests folder is searched,
		// and this file, in a folder no search has listed, isn't found
		AddFile("Plugins/P/Source/Added/Added.Build.cs");
		DirectoryReference pluginDirectory = DirectoryReference.Combine(RootDirectory, "Plugins", "P");
		Rules.PopulateWithoutSaving([DirectoryReference.Combine(pluginDirectory, "Source"), DirectoryReference.Combine(pluginDirectory, "Tests")]);

		AssertFiles(Rules.Get([pluginDirectory], Rules.RulesFileType.Module), "Plugins/P/Source/PMod/PMod.Build.cs", "Plugins/P/Tests/T/T.Build.cs");
	}

	[TestMethod]
	public void SearchesWithoutSavingSaveNothing()
	{
		Rules.PopulateWithoutSaving([RootDirectory]);

		// It takes no scanner, so the default scanner's directory is the only place it could save to
		CachedDirectoryScanner defaultScanner = new(DirectoryScanner.DefaultCacheDirectory, NullLogger.Instance);
		Assert.IsFalse(defaultScanner.TryGetSavedScan("Rules", RootDirectory, out _));
	}

	[TestMethod]
	public void PopulateSavesNothingByDefault()
	{
		Rules.Populate([RootDirectory]);

		CachedDirectoryScanner defaultScanner = new(DirectoryScanner.DefaultCacheDirectory, NullLogger.Instance);
		Assert.IsFalse(defaultScanner.TryGetSavedScan("Rules", RootDirectory, out _));
		AssertFoundFiles();
	}

	[TestMethod]
	public void MissingDirectoryIsNotSaved()
	{
		DirectoryReference missingDirectory = DirectoryReference.Combine(RootDirectory, "Missing");
		Rules.Populate([missingDirectory], new CachedDirectoryScanner(CacheDirectory, NullLogger.Instance));

		Assert.AreEqual(0, Rules.Get([missingDirectory], Rules.RulesFileType.Module).Count);
		Assert.IsFalse(DirectoryReference.Exists(CacheDirectory));
	}

	/// <summary>
	/// Files in the tree, relative to its root. The search stops at a directory with a module, script module, UBT plugin
	/// or .ubtignore file, searches only a plugin's Source and Build folders, skips bin and obj beside a project, and
	/// skips __External folders.
	/// </summary>
	private static readonly string[] s_treeFiles =
	[
		"Runtime/Core/Core.Build.cs",
		"Runtime/Core/Private/Nested/Nested.Build.cs",
		"Programs/Tool/Tool.Target.cs",
		"Programs/Script/Script.Automation.csproj",
		"Programs/Script/Sub/Ignored.Build.cs",
		"Programs/Plugin/Plugin.UbtPlugin.csproj",
		"Programs/Project/Project.csproj",
		"Programs/Project/bin/Bin.Build.cs",
		"Programs/Project/Other/Other.Build.cs",
		"Plugins/P/P.uplugin",
		"Plugins/P/Source/PMod/PMod.Build.cs",
		"Plugins/P/Build/P.Automation.csproj",
		"Plugins/P/Tests/T/T.Build.cs",
		"__ExternalActors/X/X.Build.cs",
		"Ignored/.ubtignore",
		"Ignored/I/I.Build.cs",
	];

	private readonly DirectoryReference _scratchDir = new(Path.Combine(Path.GetTempPath(), $"RulesTests-{Guid.NewGuid():N}"));

	private DirectoryReference RootDirectory => DirectoryReference.Combine(_scratchDir, "Root");

	private DirectoryReference CacheDirectory => DirectoryReference.Combine(_scratchDir, "Cache");

	/// <summary>
	/// Adds an empty file to the tree, and forgets the directory listings read so far, so that a later search sees it
	/// </summary>
	/// <param name="path">Path of the file, relative to the root of the tree</param>
	private void AddFile(string path)
	{
		FileReference file = FileReference.Combine(RootDirectory, path);
		DirectoryReference.CreateDirectory(file.Directory);
		FileReference.WriteAllText(file, "");

		// Each folder up to the root, since a folder only forgets its subfolders' listings if it was listed itself
		for (DirectoryReference? directory = file.Directory; directory is not null && directory.IsUnderDirectory(RootDirectory); directory = directory.ParentDirectory)
		{
			DirectoryItem.GetItemByDirectoryReference(directory).ResetCachedInfo();
		}
	}

	/// <summary>
	/// Checks that each type of rules file found under the root, each once, is what a search of the tree should find
	/// </summary>
	private void AssertFoundFiles()
	{
		AssertFiles(Rules.Get([RootDirectory], Rules.RulesFileType.Module), "Plugins/P/Source/PMod/PMod.Build.cs", "Programs/Project/Other/Other.Build.cs", "Runtime/Core/Core.Build.cs");
		AssertFiles(Rules.Get([RootDirectory], Rules.RulesFileType.Target), "Programs/Tool/Tool.Target.cs");
		AssertFiles(Rules.Get([RootDirectory], Rules.RulesFileType.AutomationModule), "Plugins/P/Build/P.Automation.csproj", "Programs/Script/Script.Automation.csproj");
		AssertFiles(Rules.Get([RootDirectory], Rules.RulesFileType.UbtPlugin), "Programs/Plugin/Plugin.UbtPlugin.csproj");
	}

	private void AssertFiles(List<FileReference> files, params string[] expectedPaths)
	{
		List<FileReference> expectedFiles = [];
		foreach (string expectedPath in expectedPaths)
		{
			expectedFiles.Add(FileReference.Combine(RootDirectory, expectedPath));
		}
		expectedFiles.Sort();
		CollectionAssert.AreEqual(expectedFiles, files);
	}
}
