// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace EpicGames.Build.Tests;

[TestClass]
public sealed class CompileScriptModulesTests
{
	[TestCleanup]
	public void DeleteScratchDirectory()
	{
		try
		{
			DirectoryReference.Delete(_scratchDir, true);
		}
		catch (IOException)
		{
			// A leaked temp directory is not worth failing a test over.
		}
	}

	[TestMethod]
	public void ReferenceToInvalidRecordIsInvalidReference()
	{
		FileReference library = AddRecord("Library", CsProjBuildRecord.CurrentVersion - 1);
		FileReference app = AddRecord("App", CsProjBuildRecord.CurrentVersion, library);
		FileReference other = AddRecord("Other", CsProjBuildRecord.CurrentVersion);

		Validate([app, other]);

		Assert.AreEqual(CsProjBuildRecordStatus.Invalid, _records[library].Status);
		Assert.AreEqual(CsProjBuildRecordStatus.InvalidReference, _records[app].Status);
		Assert.AreEqual(CsProjBuildRecordStatus.Valid, _records[other].Status);
	}

	[TestMethod]
	public void OwnCheckExceptionIsThrownOnlyWhereReached()
	{
		FileReference broken = AddRecord("Broken", CsProjBuildRecord.CurrentVersion);
		_records[broken].BuildRecord.TargetPath = null;
		FileReference app = AddRecord("App", CsProjBuildRecord.CurrentVersion);

		Validate([app]);

		Assert.AreEqual(CsProjBuildRecordStatus.Valid, _records[app].Status);
		Assert.AreEqual(CsProjBuildRecordStatus.Unknown, _records[broken].Status);
		Assert.ThrowsExactly<ArgumentNullException>(() => Validate([broken]));
	}

	[TestMethod]
	public void OnlyReachableRecordsAreFound()
	{
		FileReference library = AddRecord("Library", CsProjBuildRecord.CurrentVersion);
		FileReference app = AddRecord("App", CsProjBuildRecord.CurrentVersion, library);
		AddRecord("Other", CsProjBuildRecord.CurrentVersion);

		List<CsProjBuildRecordEntry> found = CompileScriptModule.FindReachableUnvalidatedRecords(_records, [app]);

		Assert.IsTrue(found.Select(x => x.ProjectFile).ToHashSet().SetEquals([app, library]));
	}

	[TestMethod]
	public void GlobRootedOutsideProjectFindsNewFile()
	{
		DirectoryReference project = DirectoryReference.Combine(_scratchDir, "Project");
		DirectoryReference.CreateDirectory(project);
		AddFile("Outside/A/Source/Old.cs");
		List<CsProjBuildRecord.Glob> globs = [new() { ItemType = "Compile", Include = [$"{_scratchDir.FullName.Replace('\\', '/')}/Outside/*/Source/**/*.cs"] }];
		HashSet<string> dependencies = ["../Outside/A/Source/Old.cs"];

		Assert.IsTrue(CompileScriptModule.ValidateGlobbedFiles(project, globs, dependencies, out _));
		AddFile("Outside/B/Source/New.cs");
		Assert.IsFalse(CompileScriptModule.ValidateGlobbedFiles(project, globs, dependencies, out string message));
		StringAssert.Contains(message, "../Outside/B/Source/New.cs", StringComparison.Ordinal);
	}

	[TestMethod]
	public void GlobRootedOutsideProjectLeavesOutRemovedFile()
	{
		DirectoryReference project = DirectoryReference.Combine(_scratchDir, "Project");
		DirectoryReference.CreateDirectory(project);
		AddFile("Outside/A/Source/Old.cs");
		AddFile("Outside/A/Source/Tests/Test.cs");
		CsProjBuildRecord.Glob glob = new() { ItemType = "Compile", Include = ["../Outside/*/Source/**/*.cs"] };
		HashSet<string> dependencies = ["../Outside/A/Source/Old.cs"];

		Assert.IsFalse(CompileScriptModule.ValidateGlobbedFiles(project, [glob], dependencies, out string message));
		StringAssert.Contains(message, "../Outside/A/Source/Tests/Test.cs", StringComparison.Ordinal);
		glob.Remove = ["../Outside/*/Source/Tests/**"];
		Assert.IsTrue(CompileScriptModule.ValidateGlobbedFiles(project, [glob], dependencies, out _));
	}

	[TestMethod]
	public void GlobbedFileMatchesDependencyIgnoringCaseOnCaseInsensitiveFileSystems()
	{
		// MSBuild records an include's fixed part as written, which a file system that ignores case lets differ from the
		// folder's own case
		AddFile("Project/Automation/Foo.Automation.cs");
		DirectoryReference project = DirectoryReference.Combine(_scratchDir, "Project");
		if (!DirectoryReference.Exists(DirectoryReference.Combine(project, "automation")))
		{
			Assert.Inconclusive("The scratch directory's file system is case-sensitive");
		}
		List<CsProjBuildRecord.Glob> globs = [new() { ItemType = "Compile", Include = ["automation/*.Automation.cs"] }];
		HashSet<string> dependencies = ["automation/Foo.Automation.cs"];

		Assert.IsTrue(CompileScriptModule.ValidateGlobbedFiles(project, globs, dependencies, out _));
	}

	[TestMethod]
	public void ProbedFileThatAppearsMakesRecordInvalid()
	{
		FileReference app = AddRecord("App", CsProjBuildRecord.CurrentVersion);
		_records[app].BuildRecord.FileProbes["../Directory.Build.props"] = false;

		Validate([app]);
		Assert.AreEqual(CsProjBuildRecordStatus.Valid, _records[app].Status);

		AddFile("Directory.Build.props");
		_records[app].Status = CsProjBuildRecordStatus.Unknown;
		Validate([app]);
		Assert.AreEqual(CsProjBuildRecordStatus.Invalid, _records[app].Status);
		StringAssert.Contains(_records[app].InvalidReason, "../Directory.Build.props", StringComparison.Ordinal);
	}

	[TestMethod]
	public void ProbedPathThatGoesMakesRecordInvalid()
	{
		AddFile("App/Optional.props");
		FileReference app = AddRecord("App", CsProjBuildRecord.CurrentVersion);
		_records[app].BuildRecord.PathProbes["Optional.props"] = true;

		Validate([app]);
		Assert.AreEqual(CsProjBuildRecordStatus.Valid, _records[app].Status);

		FileReference.Delete(FileReference.Combine(_scratchDir, "App/Optional.props"));
		_records[app].Status = CsProjBuildRecordStatus.Unknown;
		Validate([app]);
		Assert.AreEqual(CsProjBuildRecordStatus.Invalid, _records[app].Status);
		StringAssert.Contains(_records[app].InvalidReason, "Optional.props", StringComparison.Ordinal);
	}

	[TestMethod]
	public void DirectorySatisfiesPathProbeButNotFileProbe()
	{
		AddFile("App/Data/Table.bin");
		FileReference app = AddRecord("App", CsProjBuildRecord.CurrentVersion);
		_records[app].BuildRecord.FileProbes["Data"] = false;
		_records[app].BuildRecord.PathProbes["Data"] = true;

		Validate([app]);

		Assert.AreEqual(CsProjBuildRecordStatus.Valid, _records[app].Status);
	}

	private readonly DirectoryReference _scratchDir = new(Path.Combine(Path.GetTempPath(), $"CompileScriptModulesTests-{Guid.NewGuid():N}"));
	private readonly Dictionary<FileReference, CsProjBuildRecordEntry> _records = [];

	/// <summary>
	/// Adds the build record of a project whose target is built and which has nothing else to check.
	/// </summary>
	/// <param name="name">Name of the project</param>
	/// <param name="version">Version of the build record</param>
	/// <param name="reference">Project it references, whose record was added before it</param>
	/// <returns>The project file</returns>
	private FileReference AddRecord(string name, int version, FileReference? reference = null)
	{
		FileReference project = FileReference.Combine(_scratchDir, name, $"{name}.csproj");
		FileReference target = FileReference.Combine(project.Directory, "bin", $"{name}.dll");
		DirectoryReference.CreateDirectory(target.Directory);
		FileReference.WriteAllText(target, name);

		CsProjBuildRecord record = new()
		{
			Version = version,
			ProjectPath = project.GetFileName(),
			TargetPath = target.MakeRelativeTo(project.Directory),
			TargetBuildTime = File.GetLastWriteTime(target.FullName),
		};
		if (reference is not null)
		{
			record.AllProjectReferences.Add(new CsProjBuildRecordRef
			{
				ProjectPath = reference.MakeRelativeTo(project.Directory),
				TargetBuildTime = _records[reference].BuildRecord.TargetBuildTime,
			});
		}
		_records.Add(project, new CsProjBuildRecordEntry(project, project.ChangeExtension(".json"), record));
		return project;
	}

	/// <summary>
	/// Writes a file in the scratch directory.
	/// </summary>
	/// <param name="path">Path of the file under the scratch directory</param>
	private void AddFile(string path)
	{
		FileReference file = FileReference.Combine(_scratchDir, path);
		DirectoryReference.CreateDirectory(file.Directory);
		FileReference.WriteAllText(file, path);
	}

	/// <summary>
	/// Validates the records of the given projects and of the projects they reference.
	/// </summary>
	/// <param name="projects">Projects whose records to validate</param>
	private void Validate(IReadOnlyCollection<FileReference> projects)
	{
		CompileScriptModule.Hook hook = new(NullLogger.Instance, Rules.RulesFileType.AutomationModule);
		CompileScriptModule.ValidateBuildRecords(_records, projects, hook, NullLogger.Instance);
	}
}
