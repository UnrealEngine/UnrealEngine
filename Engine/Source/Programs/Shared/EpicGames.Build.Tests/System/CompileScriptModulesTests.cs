// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Hashing;
using System.Linq;
using System.Text.Json;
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

	[TestMethod]
	public void OtherKindsRecordReplacesOneThatFailsItsOwnChecks()
	{
		FileReference library = AddRecord("Library", CsProjBuildRecord.CurrentVersion);
		FileReference app = AddRecord("App", CsProjBuildRecord.CurrentVersion, library);
		DateTime buildTime = RebuildTarget(library);
		WriteOtherRecord(library, x => x.TargetBuildTime = buildTime);

		Validate([app]);
		Assert.AreEqual(CsProjBuildRecordStatus.Invalid, _records[library].Status);

		_records[library].Status = CsProjBuildRecordStatus.Unknown;
		_records[app].Status = CsProjBuildRecordStatus.Unknown;
		List<CsProjBuildRecordEntry> replacements = Validate([app], useOtherRecords: true);

		Assert.AreEqual(CsProjBuildRecordStatus.Valid, _records[library].Status);
		Assert.AreEqual(buildTime, _records[library].BuildRecord.TargetBuildTime);
		Assert.AreEqual(FileReference.Combine(_scratchDir, "Intermediate", "ScriptModules", "Library.json"), _records[library].BuildRecordFile);
		Assert.AreSame(_records[library], Assert.ContainsSingle(replacements));
		Assert.AreEqual(CsProjBuildRecordStatus.InvalidReference, _records[app].Status);
	}

	[TestMethod]
	public void OtherKindsRecordThatFailsItsOwnChecksIsNotUsed()
	{
		FileReference library = AddRecord("Library", CsProjBuildRecord.CurrentVersion);
		DateTime buildTime = RebuildTarget(library);
		WriteOtherRecord(library, x => x.TargetBuildTime = buildTime.AddMinutes(1));

		List<CsProjBuildRecordEntry> replacements = Validate([library], useOtherRecords: true);

		Assert.AreEqual(CsProjBuildRecordStatus.Invalid, _records[library].Status);
		StringAssert.Contains(_records[library].InvalidReason, "no recorded content hash", StringComparison.Ordinal);
		Assert.IsEmpty(replacements);
	}

	[TestMethod]
	public void PluginRecordIsNotReplacedOrUsedAsReplacement()
	{
		FileReference plugin = AddRecord("Plugin", CsProjBuildRecord.CurrentVersion - 1);
		_records[plugin].BuildRecord.IsPluginProject = true;
		WriteOtherRecord(plugin, x => x.IsPluginProject = false);
		FileReference library = AddRecord("Library", CsProjBuildRecord.CurrentVersion - 1);
		AddFile("Library/bin/Library.deps.json");
		ulong depsFileHash = XxHash3.HashToUInt64(FileReference.ReadAllBytes(FileReference.Combine(_scratchDir, "Library/bin/Library.deps.json")));
		WriteOtherRecord(library, x =>
		{
			x.IsPluginProject = true;
			x.DepsFileHash = depsFileHash;
		});

		List<CsProjBuildRecordEntry> replacements = Validate([plugin, library], useOtherRecords: true);

		Assert.AreEqual(CsProjBuildRecordStatus.Invalid, _records[plugin].Status);
		Assert.AreEqual(CsProjBuildRecordStatus.Invalid, _records[library].Status);
		Assert.IsEmpty(replacements);
	}

	[TestMethod]
	public void OtherKindsRecordOfAnotherProjectIsNotUsed()
	{
		FileReference library = AddRecord("Library", CsProjBuildRecord.CurrentVersion - 1);
		FileReference other = AddRecord("Other", CsProjBuildRecord.CurrentVersion);
		WriteOtherRecord(library, x => x.ProjectPath = other.MakeRelativeTo(DirectoryReference.Combine(_scratchDir, "Intermediate", "ScriptModules.UBT")));

		List<CsProjBuildRecordEntry> replacements = Validate([library], useOtherRecords: true);

		Assert.AreEqual(CsProjBuildRecordStatus.Invalid, _records[library].Status);
		Assert.IsEmpty(replacements);
	}

	[TestMethod]
	public void UnusableOtherKindsRecordLeavesProjectInvalid()
	{
		FileReference malformed = AddRecord("Malformed", CsProjBuildRecord.CurrentVersion - 1);
		FileReference.WriteAllText(WriteOtherRecord(malformed, _ => { }), "{ \"Version\": ");
		FileReference throwing = AddRecord("Throwing", CsProjBuildRecord.CurrentVersion - 1);
		WriteOtherRecord(throwing, x => x.TargetPath = null);

		List<CsProjBuildRecordEntry> replacements = Validate([malformed, throwing], useOtherRecords: true);

		Assert.AreEqual(CsProjBuildRecordStatus.Invalid, _records[malformed].Status);
		Assert.AreEqual(CsProjBuildRecordStatus.Invalid, _records[throwing].Status);
		StringAssert.Contains(_records[throwing].InvalidReason, "version", StringComparison.Ordinal);
		Assert.IsEmpty(replacements);
		Assert.IsEmpty(new CompileScriptModule.Hook(NullLogger.Instance, Rules.RulesFileType.AutomationModule).FindOtherBuildRecords(_records[malformed]));
	}

	[TestMethod]
	public void ProjectsOnlyAReplacementReferencesAreValidated()
	{
		FileReference core = AddRecord("Core", CsProjBuildRecord.CurrentVersion - 1);
		FileReference library = AddRecord("Library", CsProjBuildRecord.CurrentVersion - 1);
		WriteOtherRecord(library, x => x.AllProjectReferences.Add(new CsProjBuildRecordRef
		{
			ProjectPath = core.MakeRelativeTo(library.Directory),
			TargetBuildTime = _records[core].BuildRecord.TargetBuildTime,
		}));

		Validate([library], useOtherRecords: true);

		Assert.AreEqual(CsProjBuildRecordStatus.Invalid, _records[core].Status);
		Assert.AreEqual(CsProjBuildRecordStatus.InvalidReference, _records[library].Status);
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
		FileReference recordFile = FileReference.Combine(_scratchDir, "Intermediate", "ScriptModules", $"{name}.json");
		_records.Add(project, new CsProjBuildRecordEntry(project, recordFile, record));
		return project;
	}

	/// <summary>
	/// Writes another kind of script module build's record of a project: a copy of the one added for it, at the current
	/// version, with the given changes.
	/// </summary>
	/// <param name="project">The project, whose record was added</param>
	/// <param name="change">Changes to make to the copy</param>
	/// <returns>The record file written</returns>
	private FileReference WriteOtherRecord(FileReference project, Action<CsProjBuildRecord> change)
	{
		DirectoryReference otherDirectory = DirectoryReference.Combine(_scratchDir, "Intermediate", "ScriptModules.UBT");
		string json = JsonSerializer.Serialize(_records[project].BuildRecord, CsProjBuildRecordJsonSerializerContext.Default.CsProjBuildRecord);
		CsProjBuildRecord record = JsonSerializer.Deserialize(json, CsProjBuildRecordJsonSerializerContext.Default.CsProjBuildRecord)
			?? throw new InvalidDataException("A build record serialized as null");
		record.Version = CsProjBuildRecord.CurrentVersion;
		record.ProjectPath = project.MakeRelativeTo(otherDirectory);
		change(record);

		FileReference file = FileReference.Combine(otherDirectory, _records[project].BuildRecordFile.GetFileName());
		DirectoryReference.CreateDirectory(otherDirectory);
		FileReference.WriteAllText(file, JsonSerializer.Serialize(record, CsProjBuildRecordJsonSerializerContext.Default.CsProjBuildRecord));
		return file;
	}

	/// <summary>
	/// Rewrites a project's target with new content, a minute after its record says it was built, as another kind of
	/// script module build would.
	/// </summary>
	/// <param name="project">The project, whose record was added</param>
	/// <returns>The target's new write time</returns>
	private DateTime RebuildTarget(FileReference project)
	{
		CsProjBuildRecord record = _records[project].BuildRecord;
		FileReference target = FileReference.Combine(project.Directory, record.TargetPath ?? String.Empty);
		FileReference.WriteAllText(target, $"{project.GetFileNameWithoutExtension()} rebuilt");
		File.SetLastWriteTime(target.FullName, record.TargetBuildTime.AddMinutes(1));
		return File.GetLastWriteTime(target.FullName);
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
	/// <param name="useOtherRecords">
	/// Whether to try other kinds of script module build's records in place of failing ones
	/// </param>
	/// <returns>The records used in place of others</returns>
	private List<CsProjBuildRecordEntry> Validate(IReadOnlyCollection<FileReference> projects, bool useOtherRecords = false)
	{
		CompileScriptModule.Hook hook = new(NullLogger.Instance, Rules.RulesFileType.AutomationModule);
		return CompileScriptModule.ValidateBuildRecords(_records, projects, hook, useOtherRecords ? hook.FindOtherBuildRecords : null, NullLogger.Instance);
	}
}
