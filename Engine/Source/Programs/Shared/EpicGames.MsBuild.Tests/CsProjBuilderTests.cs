// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.MsBuild.Tests;

[TestClass]
public sealed class CsProjBuilderTests
{
	[TestInitialize]
	public void CreateTempDirectory()
	{
		_tempDirectory = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), $"CsProjBuilderTests_{Guid.NewGuid():N}");
		DirectoryReference.CreateDirectory(_tempDirectory);
	}

	[TestCleanup]
	public void DeleteTempDirectory()
	{
		FileUtils.ForceDeleteDirectory(_tempDirectory);
	}

	[TestMethod]
	public void ReferencesThroughOtherProjectsAreListed()
	{
		AddProject("Module", ["Library"]);
		AddProject("Library", ["Core"]);
		AddProject("Core", []);

		CsProjBuilder.UpdateAllProjectReferences(_records);

		CollectionAssert.AreEquivalent(new[] { "Library", "Core" }, Listed("Module"));
		CollectionAssert.AreEquivalent(new[] { "Core" }, Listed("Library"));
		Assert.IsEmpty(Listed("Core"));
	}

	[TestMethod]
	public void ProjectReachedTwiceIsListedOnce()
	{
		AddProject("Module", ["Library", "Core"]);
		AddProject("Library", ["Core"]);
		AddProject("Core", []);

		CsProjBuilder.UpdateAllProjectReferences(_records);

		CollectionAssert.AreEquivalent(new[] { "Library", "Core" }, Listed("Module"));
	}

	[TestMethod]
	public void ListedReferenceKeepsWhatTheProjectWasBuiltAgainst()
	{
		// The module was built before the library gained its reference, so only the library is listed with what it was built
		// against, and the new reference has nothing recorded.
		CsProjBuildRecordEntry module = AddProject("Module", ["Library"]);
		module.BuildRecord.AllProjectReferences = [Reference("Library", targetHash: 1, refAssemblyHash: 2)];
		AddProject("Library", ["Core"]);
		AddProject("Core", []);

		CsProjBuilder.UpdateAllProjectReferences(_records);

		CsProjBuildRecordRef library = module.BuildRecord.AllProjectReferences.Single(x => Name(x) == "Library");
		Assert.AreEqual(1UL, library.TargetHash);
		Assert.AreEqual(2UL, library.RefAssemblyHash);
		Assert.IsNull(module.BuildRecord.AllProjectReferences.Single(x => Name(x) == "Core").TargetHash);
	}

	[TestMethod]
	public void ReferenceDroppedFurtherDownIsNoLongerListed()
	{
		CsProjBuildRecordEntry module = AddProject("Module", ["Library"]);
		module.BuildRecord.AllProjectReferences = [Reference("Library", targetHash: 1), Reference("Core", targetHash: 2)];
		AddProject("Library", []);
		AddProject("Core", []);

		CsProjBuilder.UpdateAllProjectReferences(_records);

		CollectionAssert.AreEquivalent(new[] { "Library" }, Listed("Module"));
	}

	[TestMethod]
	public void ReferenceWithoutARecordIsListedButNotFollowed()
	{
		AddProject("Module", ["Library"]);

		CsProjBuilder.UpdateAllProjectReferences(_records);

		CollectionAssert.AreEquivalent(new[] { "Library" }, Listed("Module"));
	}

	[TestMethod]
	public void ReferenceCycleEnds()
	{
		// A cycle evaluates without complaint and only fails the build that follows, so walking it has to end.
		AddProject("First", ["Second"]);
		AddProject("Second", ["First"]);

		CsProjBuilder.UpdateAllProjectReferences(_records);

		CollectionAssert.AreEquivalent(new[] { "Second" }, Listed("First"));
		CollectionAssert.AreEquivalent(new[] { "First" }, Listed("Second"));
	}

	[TestMethod]
	public void PluginCopyOfAChangedProjectIsStale()
	{
		// The plugin's copy is the library's last build, but the library's own content has changed, so the build about to run
		// replaces it.
		AddProject("Library", [], targetHash: 1);
		AddPluginWithCopyOf("Library", recordedHash: 1);
		HashSet<FileReference> changedProjects = [ProjectFile("Library")];

		(FileReference Project, FileReference Reference)? staleCopy = CsProjBuilder.FindStaleCopy([ProjectFile("Plugin")], changedProjects, _records);

		Assert.AreEqual((ProjectFile("Plugin"), ProjectFile("Library")), staleCopy);
	}

	[TestMethod]
	public void PluginCopyOfAProjectRebuiltSinceIsStale()
	{
		// An earlier build that left the plugin out rebuilt the library, so the plugin's copy is from the build before.
		AddProject("Library", [], targetHash: 2);
		AddPluginWithCopyOf("Library", recordedHash: 1);
		HashSet<FileReference> changedProjects = [];

		(FileReference Project, FileReference Reference)? staleCopy = CsProjBuilder.FindStaleCopy([ProjectFile("Plugin")], changedProjects, _records);

		Assert.AreEqual((ProjectFile("Plugin"), ProjectFile("Library")), staleCopy);
	}

	[TestMethod]
	public void PluginCopyOfAReferenceWithNoRecordedHashIsStale()
	{
		// As for a reference the plugin has only just gained, nothing shows which build the plugin's copy is.
		AddProject("Library", [], targetHash: 1);
		AddPluginWithCopyOf("Library", recordedHash: null);
		HashSet<FileReference> changedProjects = [];

		(FileReference Project, FileReference Reference)? staleCopy = CsProjBuilder.FindStaleCopy([ProjectFile("Plugin")], changedProjects, _records);

		Assert.AreEqual((ProjectFile("Plugin"), ProjectFile("Library")), staleCopy);
	}

	[TestMethod]
	public void PluginCopyOfAnUnchangedProjectIsCurrent()
	{
		// The plugin's copy is the library's last build, and the library isn't about to be rebuilt.
		AddProject("Library", [], targetHash: 1);
		AddPluginWithCopyOf("Library", recordedHash: 1);
		HashSet<FileReference> changedProjects = [];

		(FileReference Project, FileReference Reference)? staleCopy = CsProjBuilder.FindStaleCopy([ProjectFile("Plugin")], changedProjects, _records);

		Assert.IsNull(staleCopy);
	}

	[TestMethod]
	public void ChangedProjectThePluginHoldsNoCopyOfIsIgnored()
	{
		// Plugin outputs leave out the host's assemblies, so rebuilding one leaves nothing in the plugin's output out of date.
		AddProject("Host", [], targetHash: 1);
		CsProjBuildRecordEntry plugin = AddProject("Plugin", ["Host"], isPluginProject: true);
		plugin.BuildRecord.AllProjectReferences = [Reference("Host", targetHash: 1)];
		HashSet<FileReference> changedProjects = [ProjectFile("Host")];

		(FileReference Project, FileReference Reference)? staleCopy = CsProjBuilder.FindStaleCopy([ProjectFile("Plugin")], changedProjects, _records);

		Assert.IsNull(staleCopy);
	}

	[TestMethod]
	public void LibraryCopyIsIgnored()
	{
		// The library's copy of Core goes out of date when Core is rebuilt, but nothing loads from a library's output.
		AddProject("Core", [], targetHash: 1);
		CsProjBuildRecordEntry library = AddProject("Library", ["Core"]);
		library.BuildRecord.AllProjectReferences = [Reference("Core", targetHash: 1)];
		WriteCopy("Library", "Core");
		HashSet<FileReference> changedProjects = [ProjectFile("Core")];

		(FileReference Project, FileReference Reference)? staleCopy = CsProjBuilder.FindStaleCopy([ProjectFile("Library")], changedProjects, _records);

		Assert.IsNull(staleCopy);
	}

	private readonly Dictionary<FileReference, CsProjBuildRecordEntry> _records = [];

	private DirectoryReference _tempDirectory = null!;

	private FileReference ProjectFile(string name)
	{
		return FileReference.Combine(_tempDirectory, name, $"{name}.csproj");
	}

	private CsProjBuildRecordEntry AddProject(string name, string[] directReferences, bool isPluginProject = false, ulong? targetHash = null)
	{
		CsProjBuildRecord record = new()
		{
			TargetPath = $"bin/{name}.dll",
			TargetHash = targetHash,
			IsPluginProject = isPluginProject,
			DirectProjectReferences = [.. directReferences.Select(x => $"../{x}/{x}.csproj")],
		};
		CsProjBuildRecordEntry entry = new(ProjectFile(name), FileReference.Combine(_tempDirectory, "Records", $"{name}.json"), record);
		_records.Add(entry.ProjectFile, entry);
		return entry;
	}

	private void AddPluginWithCopyOf(string reference, ulong? recordedHash)
	{
		CsProjBuildRecordEntry plugin = AddProject("Plugin", [reference], isPluginProject: true);
		plugin.BuildRecord.AllProjectReferences = [Reference(reference, recordedHash)];
		WriteCopy("Plugin", reference);
	}

	private static CsProjBuildRecordRef Reference(string name, ulong? targetHash, ulong? refAssemblyHash = null)
	{
		return new CsProjBuildRecordRef { ProjectPath = $"../{name}/{name}.csproj", TargetHash = targetHash, RefAssemblyHash = refAssemblyHash };
	}

	private void WriteCopy(string project, string reference)
	{
		FileReference copy = FileReference.Combine(_tempDirectory, project, "bin", $"{reference}.dll");
		DirectoryReference.CreateDirectory(copy.Directory);
		FileReference.WriteAllText(copy, "");
	}

	private List<string> Listed(string name)
	{
		return [.. _records[ProjectFile(name)].BuildRecord.AllProjectReferences.Select(Name)];
	}

	private static string Name(CsProjBuildRecordRef reference)
	{
		return Path.GetFileNameWithoutExtension(reference.ProjectPath);
	}
}
