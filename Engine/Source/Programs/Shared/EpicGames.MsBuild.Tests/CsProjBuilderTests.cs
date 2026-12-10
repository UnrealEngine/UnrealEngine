// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Hashing;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Build.Evaluation;
using Microsoft.Extensions.Logging.Abstractions;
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
	public void CopyThePluginDoesNotListIsIgnored()
	{
		// A build outside a script module build leaves copies of the host's assemblies in a plugin's output, but the
		// plugin's deps.json still leaves them out, so they're never loaded.
		AddProject("Host", [], targetHash: 1);
		AddPluginWithCopyOf("Host", recordedHash: 1);
		WriteDepsFile("Plugin", []);
		HashSet<FileReference> changedProjects = [ProjectFile("Host")];

		(FileReference Project, FileReference Reference)? staleCopy = CsProjBuilder.FindStaleCopy([ProjectFile("Plugin")], changedProjects, _records);

		Assert.IsNull(staleCopy);
	}

	[TestMethod]
	public void CopyBesideAMissingDepsFileIsStale()
	{
		// Nothing shows that the plugin doesn't load its copy.
		AddProject("Library", [], targetHash: 1);
		AddPluginWithCopyOf("Library", recordedHash: 1);
		FileReference.Delete(DepsFile("Plugin"));
		HashSet<FileReference> changedProjects = [ProjectFile("Library")];

		(FileReference Project, FileReference Reference)? staleCopy = CsProjBuilder.FindStaleCopy([ProjectFile("Plugin")], changedProjects, _records);

		Assert.AreEqual((ProjectFile("Plugin"), ProjectFile("Library")), staleCopy);
	}

	[TestMethod]
	public void CopyBesideAMalformedDepsFileIsStale()
	{
		// As for a missing deps.json, nothing shows that the plugin doesn't load its copy.
		AddProject("Library", [], targetHash: 1);
		AddPluginWithCopyOf("Library", recordedHash: 1);
		FileReference.WriteAllText(DepsFile("Plugin"), "{");
		HashSet<FileReference> changedProjects = [ProjectFile("Library")];

		(FileReference Project, FileReference Reference)? staleCopy = CsProjBuilder.FindStaleCopy([ProjectFile("Plugin")], changedProjects, _records);

		Assert.AreEqual((ProjectFile("Plugin"), ProjectFile("Library")), staleCopy);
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

	[TestMethod]
	public void OnlyNoneItemsCopiedToTheOutputAreListed()
	{
		// The SDK's default None glob finds both files and copies neither, so only the item that copies
		// Copied.dll is listed
		WriteFile("Copied.dll");
		WriteFile("Notes.txt");

		(List<string> items, List<string> globs) = GetCopiedNoneItemsAndGlobs("""
			<Project Sdk="Microsoft.NET.Sdk">
			  <PropertyGroup>
			    <TargetFramework>net10.0</TargetFramework>
			  </PropertyGroup>
			  <ItemGroup>
			    <None Include="Copied.dll" CopyToOutputDirectory="PreserveNewest" />
			  </ItemGroup>
			</Project>
			""");

		Assert.IsTrue(items.SequenceEqual(["Copied.dll"]));
		Assert.AreEqual(0, globs.Count);
	}

	[TestMethod]
	public void CopiedNoneGlobIsRecordedWithEveryItemItFinds()
	{
		// Validation treats a file a recorded glob finds that the record doesn't list as new, so the .pdb is
		// listed although it isn't copied
		WriteFile("Natives/Library.dll");
		WriteFile("Natives/Library.pdb");

		(List<string> items, List<string> globs) = GetCopiedNoneItemsAndGlobs("""
			<Project>
			  <ItemGroup>
			    <None Include="Natives/**" CopyToOutputDirectory="PreserveNewest" />
			    <None Update="Natives/Library.pdb" CopyToOutputDirectory="Never" />
			  </ItemGroup>
			</Project>
			""");

		Assert.IsTrue(items.SequenceEqual(["Natives/Library.dll", "Natives/Library.pdb"]));
		Assert.IsTrue(globs.SequenceEqual(["Natives/**"]));
	}

	[TestMethod]
	public void NoneGlobTheItemDefinitionCopiesIsRecorded()
	{
		WriteFile("Data/Table.bin");
		WriteFile("Docs/Readme.md");

		(List<string> items, List<string> globs) = GetCopiedNoneItemsAndGlobs("""
			<Project>
			  <ItemDefinitionGroup>
			    <None>
			      <CopyToOutputDirectory>PreserveNewest</CopyToOutputDirectory>
			    </None>
			  </ItemDefinitionGroup>
			  <ItemGroup>
			    <None Include="Data/*.bin" />
			    <None Include="Docs/*.md" CopyToOutputDirectory="Never" />
			  </ItemGroup>
			</Project>
			""");

		Assert.IsTrue(items.SequenceEqual(["Data/Table.bin"]));
		Assert.IsTrue(globs.SequenceEqual(["Data/*.bin"]));
	}

	[TestMethod]
	public void NoneGlobWithConditionalCopyMetadataIsRecorded()
	{
		// The condition doesn't hold, so the item definition copies Table.bin
		WriteFile("Data/Table.bin");

		(List<string> items, List<string> globs) = GetCopiedNoneItemsAndGlobs("""
			<Project>
			  <ItemDefinitionGroup>
			    <None>
			      <CopyToOutputDirectory>PreserveNewest</CopyToOutputDirectory>
			    </None>
			  </ItemDefinitionGroup>
			  <ItemGroup>
			    <None Include="Data/*.bin">
			      <CopyToOutputDirectory Condition="'$(SkipData)' == 'true'">Never</CopyToOutputDirectory>
			    </None>
			  </ItemGroup>
			</Project>
			""");

		Assert.IsTrue(items.SequenceEqual(["Data/Table.bin"]));
		Assert.IsTrue(globs.SequenceEqual(["Data/*.bin"]));
	}

	[TestMethod]
	public void NoneUpdateThatCopiesRecordsEveryNoneGlob()
	{
		// No file matches the Update yet, but one added to Fixtures would be copied, so the SDK's default None glob,
		// which would find it, is recorded
		WriteFile("Readme.md");

		(List<string> items, List<string> globs) = GetCopiedNoneItemsAndGlobs("""
			<Project Sdk="Microsoft.NET.Sdk">
			  <PropertyGroup>
			    <TargetFramework>net10.0</TargetFramework>
			  </PropertyGroup>
			  <ItemGroup>
			    <None Update="Fixtures/*.txt" CopyToOutputDirectory="PreserveNewest" />
			  </ItemGroup>
			</Project>
			""");

		Assert.IsTrue(items.SequenceEqual(["Readme.md"]));
		Assert.IsTrue(globs.SequenceEqual(["**/*"]));
	}

	[TestMethod]
	public void ExistsConditionsAreRecordedAsPathProbes()
	{
		WriteFile("Data/Table.bin");

		(_, Dictionary<string, bool> paths, _) = GetProbesAndImportGlobs("""
			<Project>
			  <Import Project="Optional.props" Condition="Exists('Optional.props')" />
			  <PropertyGroup Condition="Exists('Data')">
			    <HasData>true</HasData>
			  </PropertyGroup>
			</Project>
			""");

		Assert.IsFalse(paths["Optional.props"]);
		Assert.IsTrue(paths["Data"]);
	}

	[TestMethod]
	public void UpwardSearchIsRecordedAsFileProbes()
	{
		// Named uniquely, since the search goes on above the temp directory, which other processes share
		string marker = $"{Guid.NewGuid():N}.txt";

		(Dictionary<string, bool> files, _, _) = GetProbesAndImportGlobs($$"""
			<Project>
			  <PropertyGroup>
			    <MarkerDirectory>$([MSBuild]::GetDirectoryNameOfFileAbove($(MSBuildProjectDirectory), {{marker}}))</MarkerDirectory>
			  </PropertyGroup>
			</Project>
			""");

		Assert.IsFalse(files[marker]);
		Assert.IsFalse(files[$"../{marker}"]);
	}

	[TestMethod]
	public void ProbesUnderOutputDirectoriesAreLeftOut()
	{
		(_, Dictionary<string, bool> paths, _) = GetProbesAndImportGlobs("""
			<Project>
			  <PropertyGroup>
			    <BaseIntermediateOutputPath>obj/</BaseIntermediateOutputPath>
			  </PropertyGroup>
			  <Import Project="obj/Generated.props" Condition="Exists('obj/Generated.props')" />
			  <Import Project="Optional.props" Condition="Exists('Optional.props')" />
			</Project>
			""");

		Assert.IsTrue(paths.Keys.SequenceEqual(["Optional.props"]));
	}

	[TestMethod]
	public void ProbesForExistingDependenciesAreLeftOut()
	{
		WriteProjectFile("Imported.props");
		WriteFile("Data/Table.bin");

		(_, Dictionary<string, bool> paths, _) = GetProbesAndImportGlobs("""
			<Project>
			  <Import Project="Imported.props" Condition="Exists('Imported.props')" />
			  <PropertyGroup Condition="Exists('Data')">
			    <HasData>true</HasData>
			  </PropertyGroup>
			  <PropertyGroup Condition="Exists('Generated.cs')">
			    <HasGenerated>true</HasGenerated>
			  </PropertyGroup>
			</Project>
			""", dependencies: ["Imported.props", "Generated.cs"]);

		Assert.IsTrue(paths.Keys.Order(StringComparer.Ordinal).SequenceEqual(["Data", "Generated.cs"]));
	}

	[TestMethod]
	public void OuterEvaluationOfMultiTargetedProjectIsRecorded()
	{
		// TargetFramework is set for the inner evaluation, so only the outer one tests for Outer.txt
		(_, Dictionary<string, bool> paths, _) = GetProbesAndImportGlobs("""
			<Project>
			  <PropertyGroup>
			    <TargetFrameworks>net8.0;net9.0</TargetFrameworks>
			  </PropertyGroup>
			  <PropertyGroup Condition="'$(TargetFramework)' == '' And Exists('Outer.txt')">
			    <TargetFrameworks>net8.0</TargetFrameworks>
			  </PropertyGroup>
			</Project>
			""");

		Assert.IsFalse(paths["Outer.txt"]);
	}

	[TestMethod]
	public void SdkProbesAreLeftOut()
	{
		(Dictionary<string, bool> files, Dictionary<string, bool> paths, _) = GetProbesAndImportGlobs("""
			<Project Sdk="Microsoft.NET.Sdk">
			  <PropertyGroup>
			    <TargetFramework>net10.0</TargetFramework>
			  </PropertyGroup>
			</Project>
			""");

		DirectoryReference dotnetDirectory = new RunningDotnet().DotnetDirectory;
		Assert.IsFalse(files.Keys.Concat(paths.Keys).Any(x => FileReference.Combine(_tempDirectory, x).IsUnderDirectory(dotnetDirectory)));
		Assert.IsFalse(paths["Project.csproj.user"]);
	}

	[TestMethod]
	public void WildcardImportsKnownToHaveBeenExpandedAreRecorded()
	{
		// Skipped's condition doesn't hold, so it imports nothing although it would find a file, and recording it would
		// make every validation take that file for a new one
		WriteProjectFile("Found/A.props");
		WriteProjectFile("Property/B.props");
		WriteProjectFile("Skipped/C.props");

		(_, _, List<string> importGlobs) = GetProbesAndImportGlobs("""
			<Project>
			  <PropertyGroup>
			    <PropertyDirectory>Property/</PropertyDirectory>
			  </PropertyGroup>
			  <Import Project="Found/*.props" Condition="'$(OS)' != 'None'" />
			  <Import Project="$(PropertyDirectory)*.props" />
			  <Import Project="Skipped/*.props" Condition="'$(OS)' == 'None'" />
			  <Import Project="Unconditional/*.props" />
			</Project>
			""");

		Assert.IsTrue(importGlobs.SequenceEqual(["Found/*.props", "Unconditional/*.props"]));
	}

	[TestMethod]
	public void WildcardImportsUnderOutputDirectoriesAreLeftOut()
	{
		// obj*.props finds files beside the obj directory rather than in it
		(_, _, List<string> importGlobs) = GetProbesAndImportGlobs("""
			<Project>
			  <PropertyGroup>
			    <BaseIntermediateOutputPath>obj/</BaseIntermediateOutputPath>
			  </PropertyGroup>
			  <Import Project="obj/*.props" />
			  <Import Project="obj*.props" />
			</Project>
			""");

		Assert.IsTrue(importGlobs.SequenceEqual(["obj*.props"]));
	}

	[TestMethod]
	public void CompletedRecordsDescribeBuiltProjectAndItsReference()
	{
		FileReference app = WriteBuiltProject("App", "<ProjectReference Include=\"../Library/Library.csproj\" />");
		WriteBuiltProject("Library", "");

		Assert.IsTrue(CsProjBuilder.WritePendingBuildRecords([app], PendingDirectory, new Dictionary<string, string>(), new FileSystemBuildHook(), NullLogger.Instance));

		// Rewritten by the build
		FileReference libraryTarget = FileReference.Combine(_tempDirectory, "Library", "bin", "Library.dll");
		FileReference.WriteAllText(libraryTarget, "Library, rebuilt");
		File.SetLastWriteTime(libraryTarget.FullName, DateTime.Now.AddMinutes(1));
		Assert.IsTrue(CsProjBuilder.CompleteBuildRecords(ReadBuildRecords(PendingDirectory), [app], RecordDirectory, new FileSystemBuildHook(), NullLogger.Instance));

		CsProjBuildRecord appRecord = ReadBuildRecord(RecordDirectory, "App");
		CsProjBuildRecord libraryRecord = ReadBuildRecord(RecordDirectory, "Library");
		Assert.AreEqual("../App/App.csproj", appRecord.ProjectPath);
		Assert.IsTrue(appRecord.Dependencies.Order(StringComparer.Ordinal).SequenceEqual(["App.cs", "App.csproj"]));
		Assert.IsTrue(appRecord.DependencyHashes.Keys.Order(StringComparer.Ordinal).SequenceEqual(["App.cs", "App.csproj"]));
		Assert.AreEqual(HashOf("App/bin/App.dll"), appRecord.TargetHash);
		Assert.AreEqual(FileReference.GetLastWriteTime(libraryTarget), libraryRecord.TargetBuildTime);
		Assert.AreEqual(HashOf("Library/bin/Library.dll"), libraryRecord.TargetHash);
		CsProjBuildRecordRef reference = appRecord.AllProjectReferences.Single();
		Assert.AreEqual("../Library/Library.csproj", reference.ProjectPath);
		Assert.AreEqual(libraryRecord.TargetBuildTime, reference.TargetBuildTime);
		Assert.AreEqual(HashOf("Library/bin/Library.dll"), reference.TargetHash);
	}

	[TestMethod]
	public void CompletedRecordsKeepDependencyHashesFromBeforeTheBuild()
	{
		FileReference app = WriteBuiltProject("App", "");
		ulong hashBeforeBuild = HashOf("App/App.cs");
		Assert.IsTrue(CsProjBuilder.WritePendingBuildRecords([app], PendingDirectory, new Dictionary<string, string>(), new FileSystemBuildHook(), NullLogger.Instance));

		// Changed after the build read it
		FileReference.WriteAllText(FileReference.Combine(_tempDirectory, "App", "App.cs"), "class App { int _field; }");
		Assert.IsTrue(CsProjBuilder.CompleteBuildRecords(ReadBuildRecords(PendingDirectory), [app], RecordDirectory, new FileSystemBuildHook(), NullLogger.Instance));

		Assert.AreEqual(hashBeforeBuild, ReadBuildRecord(RecordDirectory, "App").DependencyHashes["App.cs"]);
	}

	[TestMethod]
	public void RecordsCopiedForAReferenceCoverItAndWhatItReferences()
	{
		FileReference app = WriteBuiltProject("App", "<ProjectReference Include=\"../Library/Library.csproj\" />");
		FileReference library = WriteBuiltProject("Library", "<ProjectReference Include=\"../Core/Core.csproj\" />");
		FileReference core = WriteBuiltProject("Core", "");
		Assert.IsTrue(CsProjBuilder.WritePendingBuildRecords([app], PendingDirectory, new Dictionary<string, string>(), new FileSystemBuildHook(), NullLogger.Instance));

		// At another depth, since a record's project path is relative to its directory
		DirectoryReference copied = DirectoryReference.Combine(_tempDirectory, "Copied", "Library.pending");
		Assert.IsTrue(CsProjBuilder.CopyPendingBuildRecords(ReadBuildRecords(PendingDirectory), [library], copied, NullLogger.Instance));

		Assert.IsTrue(ReadBuildRecords(copied).Keys.ToHashSet().SetEquals([library, core]));
		foreach (string name in (string[])["Library", "Core"])
		{
			Assert.AreEqual(WithoutProjectPath(ReadBuildRecord(PendingDirectory, name)), WithoutProjectPath(ReadBuildRecord(copied, name)));
		}
	}

	[TestMethod]
	public void CopyingRecordsWritesNoneIfOneIsMissing()
	{
		FileReference app = WriteBuiltProject("App", "<ProjectReference Include=\"../Library/Library.csproj\" />");
		FileReference library = WriteBuiltProject("Library", "<ProjectReference Include=\"../Core/Core.csproj\" />");
		WriteBuiltProject("Core", "");
		Assert.IsTrue(CsProjBuilder.WritePendingBuildRecords([app], PendingDirectory, new Dictionary<string, string>(), new FileSystemBuildHook(), NullLogger.Instance));
		FileReference.Delete(FileReference.Combine(PendingDirectory, "Core.json"));

		DirectoryReference copied = DirectoryReference.Combine(_tempDirectory, "Copied");
		Assert.IsFalse(CsProjBuilder.CopyPendingBuildRecords(ReadBuildRecords(PendingDirectory), [library], copied, NullLogger.Instance));
		Assert.IsFalse(DirectoryReference.Exists(copied));
	}

	[TestMethod]
	public void RecordsOfAPluginLeaveItsDepsFileAlone()
	{
		FileReference plugin = WriteBuiltProject("Plugin", "", "<IsUnrealPluginProject>true</IsUnrealPluginProject>");
		WriteFile("Plugin/bin/Plugin.deps.json");
		ulong depsFileHash = HashOf("Plugin/bin/Plugin.deps.json");

		Assert.IsTrue(CsProjBuilder.WritePendingBuildRecords([plugin], PendingDirectory, new Dictionary<string, string>(), new FileSystemBuildHook(), NullLogger.Instance));
		Assert.IsTrue(CsProjBuilder.CompleteBuildRecords(ReadBuildRecords(PendingDirectory), [plugin], RecordDirectory, new FileSystemBuildHook(), NullLogger.Instance));

		CsProjBuildRecord record = ReadBuildRecord(RecordDirectory, "Plugin");
		Assert.IsTrue(record.IsPluginProject);
		Assert.AreEqual(depsFileHash, HashOf("Plugin/bin/Plugin.deps.json"));
		Assert.AreEqual(depsFileHash, record.DepsFileHash);
	}

	[TestMethod]
	public void WritingRecordsFailsIfAReferenceCannotBeEvaluated()
	{
		FileReference app = WriteBuiltProject("App", "<ProjectReference Include=\"../Broken/Broken.csproj\" />");
		WriteFile("Broken/Broken.csproj");

		Assert.IsFalse(CsProjBuilder.WritePendingBuildRecords([app], PendingDirectory, new Dictionary<string, string>(), new FileSystemBuildHook(), NullLogger.Instance));
		Assert.IsTrue(FileReference.Exists(FileReference.Combine(PendingDirectory, "App.json")));
	}

	[TestMethod]
	public void RecordsCoverAReferenceOnlyEvaluationFinds()
	{
		// A path with a property in it is only known once the project is evaluated
		FileReference app = WriteBuiltProject("App", "<ProjectReference Include=\"$(LibraryProject)\" />", "<LibraryProject>../Library/Library.csproj</LibraryProject>");
		WriteBuiltProject("Library", "");

		Assert.IsTrue(CsProjBuilder.WritePendingBuildRecords([app], PendingDirectory, new Dictionary<string, string>(), new FileSystemBuildHook(), NullLogger.Instance));
		Assert.AreEqual("../Library/Library.csproj", ReadBuildRecord(PendingDirectory, "App").AllProjectReferences.Single().ProjectPath);
		Assert.IsTrue(FileReference.Exists(FileReference.Combine(PendingDirectory, "Library.json")));
	}

	[TestMethod]
	public void RecordsLeaveOutAReferenceThatDoesNotApply()
	{
		FileReference app = WriteBuiltProject("App", "<ProjectReference Include=\"../Library/Library.csproj\" Condition=\"false\" />");
		WriteBuiltProject("Library", "");

		Assert.IsTrue(CsProjBuilder.WritePendingBuildRecords([app], PendingDirectory, new Dictionary<string, string>(), new FileSystemBuildHook(), NullLogger.Instance));
		Assert.IsEmpty(ReadBuildRecord(PendingDirectory, "App").AllProjectReferences);
		Assert.IsFalse(FileReference.Exists(FileReference.Combine(PendingDirectory, "Library.json")));
	}

	[TestMethod]
	public void ReferenceWrittenWithBackslashesIsEvaluatedAhead()
	{
		// As most project files are written, which MSBuild reads the same way on every platform
		FileReference app = WriteBuiltProject("App", "<ProjectReference Include=\"..\\Library\\Library.csproj\" />");
		WriteBuiltProject("Library", "");

		Assert.IsTrue(EvaluateAhead(app).SequenceEqual(["App", "Library"]));
	}

	[TestMethod]
	public void EachRecordListsWhatItsOwnEvaluationTestedFor()
	{
		FileReference app = WriteBuiltProject("App", "<ProjectReference Include=\"../Library/Library.csproj\" />", "<AppOption Condition=\"Exists('AppOption.props')\">true</AppOption>");
		WriteBuiltProject("Library", "", "<LibraryOption Condition=\"Exists('LibraryOption.props')\">true</LibraryOption>");

		Assert.IsTrue(CsProjBuilder.WritePendingBuildRecords([app], PendingDirectory, new Dictionary<string, string>(), new FileSystemBuildHook(), NullLogger.Instance));
		Dictionary<string, bool> appProbes = ReadBuildRecord(PendingDirectory, "App").PathProbes;
		Dictionary<string, bool> libraryProbes = ReadBuildRecord(PendingDirectory, "Library").PathProbes;
		Assert.IsFalse(appProbes["AppOption.props"]);
		Assert.IsFalse(libraryProbes["LibraryOption.props"]);
		Assert.IsFalse(appProbes.Keys.Any(x => x.Contains("LibraryOption", StringComparison.Ordinal)));
		Assert.IsFalse(libraryProbes.Keys.Any(x => x.Contains("AppOption", StringComparison.Ordinal)));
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
		WriteDepsFile("Plugin", [reference]);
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

	/// <summary>
	/// Writes a project's deps.json, shaped like the SDK's, listing the project's own assembly and those of the given
	/// referenced projects.
	/// </summary>
	/// <param name="project">Name of the project</param>
	/// <param name="listedReferences">Names of the referenced projects whose assemblies it lists</param>
	private void WriteDepsFile(string project, string[] listedReferences)
	{
		string[] names = [project, .. listedReferences];
		string targets = String.Join(", ", names.Select(x => $"\"{x}/1.0.0\": {{ \"runtime\": {{ \"{x}.dll\": {{}} }} }}"));
		string libraries = String.Join(", ", names.Select(x => $"\"{x}/1.0.0\": {{ \"type\": \"project\", \"serviceable\": false, \"sha512\": \"\" }}"));
		DirectoryReference.CreateDirectory(DepsFile(project).Directory);
		FileReference.WriteAllText(DepsFile(project), $$"""
			{
				"runtimeTarget": { "name": ".NETCoreApp,Version=v10.0", "signature": "" },
				"targets": { ".NETCoreApp,Version=v10.0": { {{targets}} } },
				"libraries": { {{libraries}} }
			}
			""");
	}

	/// <summary>
	/// Gets the deps.json beside a project's target.
	/// </summary>
	/// <param name="project">Name of the project</param>
	/// <returns>The deps.json</returns>
	private FileReference DepsFile(string project) => FileReference.Combine(_tempDirectory, project, "bin", $"{project}.deps.json");

	private List<string> Listed(string name)
	{
		return [.. _records[ProjectFile(name)].BuildRecord.AllProjectReferences.Select(Name)];
	}

	private static string Name(CsProjBuildRecordRef reference)
	{
		return Path.GetFileNameWithoutExtension(reference.ProjectPath);
	}

	/// <summary>
	/// Writes an empty file in the temp directory.
	/// </summary>
	/// <param name="path">Path of the file under the temp directory</param>
	private void WriteFile(string path)
	{
		FileReference file = FileReference.Combine(_tempDirectory, path);
		DirectoryReference.CreateDirectory(file.Directory);
		FileReference.WriteAllText(file, "");
	}

	/// <summary>
	/// Writes an empty project file in the temp directory, for a project to import.
	/// </summary>
	/// <param name="path">Path of the file under the temp directory</param>
	private void WriteProjectFile(string path)
	{
		FileReference file = FileReference.Combine(_tempDirectory, path);
		DirectoryReference.CreateDirectory(file.Directory);
		FileReference.WriteAllText(file, "<Project />");
	}

	/// <summary>
	/// Evaluates a project written to the temp directory, and gets the None items and None item globs its build
	/// record lists.
	/// </summary>
	/// <param name="projectXml">Contents of the project file</param>
	/// <returns>The items' paths and the globs' include patterns, with '/' separators, sorted</returns>
	private (List<string> Items, List<string> Globs) GetCopiedNoneItemsAndGlobs(string projectXml)
	{
		return EvaluateCopiedNoneItemsAndGlobs(WriteProject(projectXml));
	}

	/// <summary>
	/// Evaluates a project written to the temp directory, and gets what its build record lists of what evaluation
	/// tested for.
	/// </summary>
	/// <param name="projectXml">Contents of the project file</param>
	/// <param name="dependencies">Dependencies the build record lists, relative to the temp directory</param>
	/// <returns>The file probes, the path probes, and the include patterns of the globs for imports, sorted</returns>
	private (Dictionary<string, bool> Files, Dictionary<string, bool> Paths, List<string> ImportGlobs) GetProbesAndImportGlobs(string projectXml, HashSet<string>? dependencies = null)
	{
		return EvaluateProbesAndImportGlobs(WriteProject(projectXml), dependencies ?? [], new RunningDotnet().DotnetDirectory);
	}

	/// <summary>
	/// Writes a project as its build would leave it: the project file, which compiles every .cs file beside it, a
	/// source file, and the assembly it builds, under bin. Registers MSBuild for evaluating it.
	/// </summary>
	/// <param name="name">Name of the project, and of its directory under the temp directory</param>
	/// <param name="items">Other items of the project, such as project references</param>
	/// <param name="properties">Other properties of the project</param>
	/// <returns>The project file</returns>
	private FileReference WriteBuiltProject(string name, string items, string properties = "")
	{
		// A target framework that is built directly, since the references of a project that isn't are left to its build
		FileReference projectFile = WriteProject($"{name}/{name}.csproj", $"""
			<Project>
			  <PropertyGroup>
			    <TargetFramework>net10.0</TargetFramework>
			    <TargetPath>$(MSBuildProjectDirectory)/bin/{name}.dll</TargetPath>
			    {properties}
			  </PropertyGroup>
			  <ItemGroup>
			    <Compile Include="*.cs" />
			    {items}
			  </ItemGroup>
			</Project>
			""");
		FileReference.WriteAllText(FileReference.Combine(projectFile.Directory, $"{name}.cs"), $"class {name} {{ }}");
		FileReference target = FileReference.Combine(projectFile.Directory, "bin", $"{name}.dll");
		DirectoryReference.CreateDirectory(target.Directory);
		FileReference.WriteAllText(target, name);
		return projectFile;
	}

	private DirectoryReference PendingDirectory => DirectoryReference.Combine(_tempDirectory, "Pending");

	private DirectoryReference RecordDirectory => DirectoryReference.Combine(_tempDirectory, "Records");

	/// <summary>
	/// Reads a build record written by <see cref="CsProjBuilder.WritePendingBuildRecords"/> or
	/// <see cref="CsProjBuilder.CompleteBuildRecords"/>.
	/// </summary>
	/// <param name="recordDirectory">Directory the records were written to</param>
	/// <param name="name">Name of the project</param>
	/// <returns>The build record</returns>
	private static CsProjBuildRecord ReadBuildRecord(DirectoryReference recordDirectory, string name)
	{
		string json = FileReference.ReadAllText(FileReference.Combine(recordDirectory, $"{name}.json"));
		return JsonSerializer.Deserialize(json, CsProjBuildRecordJsonSerializerContext.Default.CsProjBuildRecord)
			?? throw new InvalidOperationException($"The build record of {name} is empty");
	}

	/// <summary>
	/// Reads every build record in a directory, as the tools that check them load them.
	/// </summary>
	/// <param name="recordDirectory">Directory the records were written to</param>
	/// <returns>The build records, keyed by project file</returns>
	private static Dictionary<FileReference, CsProjBuildRecordEntry> ReadBuildRecords(DirectoryReference recordDirectory)
	{
		Dictionary<FileReference, CsProjBuildRecordEntry> records = [];
		foreach (FileReference file in DirectoryReference.EnumerateFiles(recordDirectory, "*.json"))
		{
			CsProjBuildRecord record = ReadBuildRecord(recordDirectory, file.GetFileNameWithoutExtension());
			FileReference projectFile = FileReference.Combine(recordDirectory, record.ProjectPath ?? throw new InvalidOperationException($"{file} names no project"));
			records.Add(projectFile, new CsProjBuildRecordEntry(projectFile, file, record));
		}
		return records;
	}

	/// <summary>
	/// Serializes a build record without its project path, which is relative to the directory the record is in.
	/// </summary>
	/// <param name="record">The build record, whose project path is cleared</param>
	/// <returns>The record's JSON</returns>
	private static string WithoutProjectPath(CsProjBuildRecord record)
	{
		record.ProjectPath = null;
		return JsonSerializer.Serialize(record, CsProjBuildRecordJsonSerializerContext.Default.CsProjBuildRecord);
	}

	/// <summary>
	/// Hashes a file in the temp directory as build records do.
	/// </summary>
	/// <param name="path">Path of the file under the temp directory</param>
	/// <returns>The file's XxHash3</returns>
	private ulong HashOf(string path)
	{
		return XxHash3.HashToUInt64(File.ReadAllBytes(FileReference.Combine(_tempDirectory, path).FullName));
	}

	/// <summary>
	/// Writes a project file in the temp directory, and registers MSBuild for evaluating it.
	/// </summary>
	/// <param name="projectXml">Contents of the project file</param>
	/// <returns>The project file</returns>
	private FileReference WriteProject(string projectXml) => WriteProject("Project.csproj", projectXml);

	/// <summary>
	/// Writes a project file in the temp directory, and registers MSBuild for evaluating it.
	/// </summary>
	/// <param name="path">Path of the project file under the temp directory</param>
	/// <param name="projectXml">Contents of the project file</param>
	/// <returns>The project file</returns>
	private FileReference WriteProject(string path, string projectXml)
	{
		RunningDotnet dotnet = new();
		DirectoryReference sdkDirectory = DirectoryReference.Combine(dotnet.DotnetDirectory, "sdk");
		int sdkCount = DirectoryReference.Exists(sdkDirectory) ? DirectoryReference.EnumerateDirectories(sdkDirectory).Count() : 0;
		if (sdkCount != 1)
		{
			Assert.Inconclusive($"MSBuild loads from an install with one SDK, such as the engine's bundled dotnet; {dotnet.DotnetDirectory} has {sdkCount}");
		}
		MsBuildSupport.RegisterMsBuildPath(dotnet);

		FileReference projectFile = FileReference.Combine(_tempDirectory, path);
		DirectoryReference.CreateDirectory(projectFile.Directory);
		FileReference.WriteAllText(projectFile, projectXml);
		return projectFile;
	}

	/// <summary>
	/// Evaluates a project and the projects its file references, as CsProjBuilder does ahead of finding references by
	/// evaluating.
	/// </summary>
	/// <remarks>
	/// Not inlined, since MSBuild's assemblies can only load once <see cref="MsBuildSupport.RegisterMsBuildPath"/> has
	/// run.
	/// </remarks>
	/// <param name="projectFile">The project file</param>
	/// <returns>The names of the projects evaluated, sorted</returns>
	[MethodImpl(MethodImplOptions.NoInlining)]
	private static List<string> EvaluateAhead(FileReference projectFile)
	{
		using ProjectCollection collection = new();
		IReadOnlyDictionary<FileReference, (Project Project, ProbeRecordingFileSystem Probes)?> evaluated = CsProjBuilder.EvaluateProjectsAndReferences(
			[projectFile], new Dictionary<FileReference, CsProjBuildRecordEntry>(), [], collection, new ProbeRoutingFileSystem());
		return [.. evaluated.Where(x => x.Value is not null).Select(x => x.Key.GetFileNameWithoutExtension()).Order(StringComparer.Ordinal)];
	}

	/// <summary>
	/// Evaluates a project, and gets the None items and None item globs its build record lists.
	/// </summary>
	/// <remarks>
	/// Not inlined, since MSBuild's assemblies can only load once <see cref="MsBuildSupport.RegisterMsBuildPath"/> has
	/// run.
	/// </remarks>
	/// <param name="projectFile">The project file</param>
	/// <returns>The items' paths and the globs' include patterns, with '/' separators, sorted</returns>
	[MethodImpl(MethodImplOptions.NoInlining)]
	private static (List<string> Items, List<string> Globs) EvaluateCopiedNoneItemsAndGlobs(FileReference projectFile)
	{
		// Directory.Build.props and the like above the temp directory are no part of the test
		using ProjectCollection collection = new(new Dictionary<string, string>
		{
			["ImportDirectoryBuildProps"] = "false",
			["ImportDirectoryBuildTargets"] = "false",
			["ImportDirectoryPackagesProps"] = "false",
		});
		Project project = collection.LoadProject(projectFile.FullName);
		List<GlobResult> globs = CsProjBuilder.GetCopiedNoneGlobs(project);
		IEnumerable<ProjectItem> items = CsProjBuilder.GetCopiedNoneItems(project, globs);
		return (
			[.. items.Select(x => x.EvaluatedInclude.Replace('\\', '/')).Order(StringComparer.Ordinal)],
			[.. globs.SelectMany(x => x.IncludeGlobs).Select(x => x.Replace('\\', '/')).Order(StringComparer.Ordinal)]);
	}

	/// <summary>
	/// Evaluates a project as the build does, and gets what its build record lists of what evaluation tested for.
	/// </summary>
	/// <remarks>
	/// Not inlined, since MSBuild's assemblies can only load once <see cref="MsBuildSupport.RegisterMsBuildPath"/> has
	/// run.
	/// </remarks>
	/// <param name="projectFile">The project file</param>
	/// <param name="dependencies">Dependencies the build record lists, relative to the project directory</param>
	/// <param name="dotnetDirectory">Directory of the dotnet install MSBuild was registered from</param>
	/// <returns>The file probes, the path probes, and the include patterns of the globs for imports, sorted</returns>
	[MethodImpl(MethodImplOptions.NoInlining)]
	private static (Dictionary<string, bool> Files, Dictionary<string, bool> Paths, List<string> ImportGlobs) EvaluateProbesAndImportGlobs(
		FileReference projectFile,
		HashSet<string> dependencies,
		DirectoryReference dotnetDirectory)
	{
		// Directory.Build.props and the like above the temp directory are no part of the test
		Dictionary<string, string> globalProperties = new()
		{
			["ImportDirectoryBuildProps"] = "false",
			["ImportDirectoryBuildTargets"] = "false",
			["ImportDirectoryPackagesProps"] = "false",
		};
		using ProjectCollection collection = new();
		(Project project, ProbeRecordingFileSystem probes) = CsProjBuilder.LoadProject(projectFile.FullName, globalProperties, collection, new ProbeRoutingFileSystem(), NullLogger.Instance)
			?? throw new InvalidOperationException($"{projectFile} could not be evaluated");
		List<DirectoryReference> untrackedDirectories = CsProjBuilder.GetUntrackedDirectories(project, dotnetDirectory);
		(Dictionary<string, bool> files, Dictionary<string, bool> paths) = CsProjBuilder.GetProbes(project, probes, dependencies, untrackedDirectories);
		List<CsProjBuildRecord.Glob> importGlobs = CsProjBuilder.GetWildcardImportGlobs(project, untrackedDirectories);
		return (files, paths, [.. importGlobs.SelectMany(x => x.Include!).Order(StringComparer.Ordinal)]);
	}
}
