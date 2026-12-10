// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Security.AccessControl;
using System.Security.Principal;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.MsBuild.Tests;

[TestClass]
public sealed class CsProjCleanerTests
{
	[TestInitialize]
	public void CreateTempDirectory()
	{
		_tempDirectory = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), $"CsProjCleanerTests_{Guid.NewGuid():N}");
		DirectoryReference.CreateDirectory(_tempDirectory);
	}

	[TestCleanup]
	public void DeleteTempDirectory()
	{
		FileUtils.ForceDeleteDirectory(_tempDirectory);
	}

	[TestMethod]
	public void ResolvedDirectoriesInsideTheProjectAreCleanable()
	{
		// Whatever the directories are called, the ones MSBuild resolves are the ones cleaned.
		Assert.IsTrue(IsCleanable(s_projectDirectory, "obj"));
		Assert.IsTrue(IsCleanable(s_projectDirectory, "bin", "Development", "net10.0"));
		Assert.IsTrue(IsCleanable(s_projectDirectory, "uatobj"));
		Assert.IsTrue(IsCleanable(s_projectDirectory, "uatbin", "Development", "net10.0"));
	}

	[TestMethod]
	public void ResolvedDirectoriesOutsideTheProjectAreCleanable()
	{
		// Script modules set their output directory outside the project.
		Assert.IsTrue(IsCleanable(s_root, "Engine", "Binaries", "DotNET", "AutomationTool", "AutomationScripts", "Gauntlet", "net10.0"));
		Assert.IsTrue(IsCleanable(s_root, "Samples", "CitySample", "Binaries", "DotNET", "AutomationScripts", "net10.0"));
	}

	[TestMethod]
	public void ProjectDirectoryAndItsAncestorsAreNotCleanable()
	{
		// Clean protects every project's directory, so that an output path set to it cannot delete its source.
		Assert.IsFalse(IsCleanable(s_projectDirectory));
		Assert.IsFalse(IsCleanable(s_root, "Engine", "Source", "Programs"));
		Assert.IsFalse(IsCleanable(s_root));
	}

	[TestMethod]
	public void DirectoriesAreDeleted()
	{
		DirectoryReference obj = CreateDirectoryWithFile("Project", "uatobj");
		DirectoryReference bin = CreateDirectoryWithFile("Project", "uatbin");

		Assert.IsTrue(CsProjCleaner.DeleteDirectories([obj, bin], NullLogger.Instance));
		Assert.IsFalse(DirectoryReference.Exists(obj));
		Assert.IsFalse(DirectoryReference.Exists(bin));
	}

	[TestMethod]
	public void MissingDirectoryIsNotAnError()
	{
		Assert.IsTrue(CsProjCleaner.DeleteDirectories([DirectoryReference.Combine(_tempDirectory, "Missing")], NullLogger.Instance));
	}

	[TestMethod]
	public void DirectoryInsideADeletedDirectoryIsNotAnError()
	{
		DirectoryReference outer = CreateDirectoryWithFile("uatbin");
		DirectoryReference inner = CreateDirectoryWithFile("uatbin", "Development", "net10.0");

		// The inner directory is given first, since the order they are given in must not matter.
		Assert.IsTrue(CsProjCleaner.DeleteDirectories([inner, outer], NullLogger.Instance));
		Assert.IsFalse(DirectoryReference.Exists(outer));
	}

	[TestMethod]
	public void DirectoryHoldingAReadOnlyFileIsLeftAlone()
	{
		DirectoryReference directory = CreateDirectoryWithFile("Binaries");
		FileReference readOnlyFile = CreateReadOnlyFile(directory);

		Assert.IsFalse(CsProjCleaner.DeleteDirectories([directory], NullLogger.Instance));
		Assert.IsTrue(FileReference.Exists(readOnlyFile));
		Assert.IsTrue(FileReference.Exists(FileReference.Combine(directory, "Output.dll")), "nothing in a directory left alone is deleted");
	}

	[TestMethod]
	public void DirectoryInsideADirectoryLeftAloneIsStillDeleted()
	{
		DirectoryReference outer = CreateDirectoryWithFile("Shared");
		FileReference readOnlyFile = CreateReadOnlyFile(outer);
		DirectoryReference inner = CreateDirectoryWithFile("Shared", "Project");

		Assert.IsFalse(CsProjCleaner.DeleteDirectories([outer, inner], NullLogger.Instance));
		Assert.IsTrue(FileReference.Exists(readOnlyFile));
		Assert.IsFalse(DirectoryReference.Exists(inner));
	}

	[TestMethod]
	public void UnlistableDirectoryIsReportedRatherThanThrown()
	{
		if (!OperatingSystem.IsWindows())
		{
			Assert.Inconclusive("This test only runs on Windows");
			return;
		}

		DirectoryReference directory = CreateDirectoryWithFile("uatbin");
		DirectoryInfo unlistable = Directory.CreateDirectory(Path.Combine(directory.FullName, "Unlistable"));
		FileSystemAccessRule denyListing = new(WindowsIdentity.GetCurrent().User!, FileSystemRights.ListDirectory, AccessControlType.Deny);
		DirectorySecurity security = unlistable.GetAccessControl();
		security.AddAccessRule(denyListing);
		unlistable.SetAccessControl(security);
		try
		{
			Assert.IsFalse(CsProjCleaner.DeleteDirectories([directory], NullLogger.Instance));
		}
		finally
		{
			security.RemoveAccessRule(denyListing);
			unlistable.SetAccessControl(security);
		}
	}

	// The IsCleanableDirectory tests never touch the file system, so their paths need not exist.
	private static readonly DirectoryReference s_root = new(Path.Combine(Path.GetTempPath(), "CsProjCleanerTests"));
	private static readonly DirectoryReference s_projectDirectory = DirectoryReference.Combine(s_root, "Engine", "Source", "Programs", "Project");

	private DirectoryReference _tempDirectory = null!;

	private static bool IsCleanable(DirectoryReference baseDirectory, params string[] fragments)
	{
		return CsProjCleaner.IsCleanableDirectory(DirectoryReference.Combine(baseDirectory, fragments), [s_projectDirectory]);
	}

	private DirectoryReference CreateDirectoryWithFile(params string[] fragments)
	{
		DirectoryReference directory = DirectoryReference.Combine(_tempDirectory, fragments);
		DirectoryReference.CreateDirectory(directory);
		FileReference.WriteAllText(FileReference.Combine(directory, "Output.dll"), "");
		return directory;
	}

	private static FileReference CreateReadOnlyFile(DirectoryReference directory)
	{
		FileReference file = FileReference.Combine(directory, "Source.cs");
		FileReference.WriteAllText(file, "");
		File.SetAttributes(file.FullName, FileAttributes.ReadOnly);
		return file;
	}
}
