// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using EpicGames.Core;
using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// The version files the client view of a p4x workspace leaves out, which are those the sync writes itself after the transfer
/// </summary>
public class P4XVersionFilesTests
{
	/// <summary>
	/// A project of a workspace in a temporary folder, which isn't read
	/// </summary>
	/// <param name="fileName">The name of the project file</param>
	/// <returns>The project</returns>
	static ProjectInfo CreateProject(string fileName)
	{
		DirectoryReference root = new DirectoryReference(Path.Join(Path.GetTempPath(), "ugs-p4x-version-files"));
		return new ProjectInfo(root, "test_client", "", $"/Project/{fileName}", FileReference.Combine(root, "Project", fileName).FullName, "//Depot/Branch", $"//Depot/Branch/Project/{fileName}", false);
	}

	/// <summary>
	/// A project config with the given lines
	/// </summary>
	/// <param name="lines">The lines</param>
	/// <returns>The config</returns>
	static ConfigFile CreateConfig(params string[] lines)
	{
		ConfigFile config = new ConfigFile();
		config.Parse(lines);
		return config;
	}

	/// <summary>
	/// Fast modular versioning V2 only has the sync write Build.version
	/// </summary>
	[Fact]
	public void FastModularVersioningV2WritesBuildVersion()
	{
		ConfigFile config = CreateConfig("[Options]", "UseFastModularVersioning=1", "UseFastModularVersioningV2=1");
		Assert.Equal([WorkspaceUpdate.BuildVersionFileName], WorkspaceUpdate.GetP4XVersionFiles(CreateProject("Project.uproject"), WorkspaceUpdateOptions.Sync, config));
	}

	/// <summary>
	/// Other versioning has the sync write the version header and object version files too
	/// </summary>
	[Fact]
	public void OtherVersioningWritesHeaders()
	{
		Assert.Equal([WorkspaceUpdate.BuildVersionFileName, WorkspaceUpdate.VersionHeaderFileName, WorkspaceUpdate.ObjectVersionFileName], WorkspaceUpdate.GetP4XVersionFiles(CreateProject("Project.uproject"), WorkspaceUpdateOptions.Sync, CreateConfig()));
		Assert.Equal([WorkspaceUpdate.BuildVersionFileName, WorkspaceUpdate.VersionHeaderFileName, WorkspaceUpdate.ObjectVersionFileName], WorkspaceUpdate.GetP4XVersionFiles(CreateProject("Project.uproject"), WorkspaceUpdateOptions.Sync, CreateConfig("[Options]", "UseFastModularVersioning=1")));
	}

	/// <summary>
	/// A UEFN project only writes version files when it syncs its base content
	/// </summary>
	[Fact]
	public void UefnWritesHeadersWithBaseContent()
	{
		ProjectInfo project = CreateProject("Project.uefnproject");
		Assert.Equal([WorkspaceUpdate.BuildVersionFileName], WorkspaceUpdate.GetP4XVersionFiles(project, WorkspaceUpdateOptions.Sync, CreateConfig()));
		Assert.Equal(3, WorkspaceUpdate.GetP4XVersionFiles(project, WorkspaceUpdateOptions.Sync | WorkspaceUpdateOptions.SyncBaseContent, CreateConfig()).Count);
	}
}
