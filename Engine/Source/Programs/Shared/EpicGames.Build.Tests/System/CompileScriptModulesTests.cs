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
	/// Validates the records of the given projects and of the projects they reference.
	/// </summary>
	/// <param name="projects">Projects whose records to validate</param>
	private void Validate(IReadOnlyCollection<FileReference> projects)
	{
		CompileScriptModule.Hook hook = new(NullLogger.Instance, Rules.RulesFileType.AutomationModule);
		CompileScriptModule.ValidateBuildRecords(_records, projects, hook, NullLogger.Instance);
	}
}
