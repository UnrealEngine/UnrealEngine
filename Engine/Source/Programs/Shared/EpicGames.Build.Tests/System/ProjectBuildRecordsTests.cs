// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace EpicGames.Build.Tests;

[TestClass]
public sealed class ProjectBuildRecordsTests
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
	public void ProjectIsUpToDateRightAfterItsRecordsAreCompleted()
	{
		FileReference app = AddBuiltProject("App", "<ProjectReference Include=\"../Library/Library.csproj\" />");
		AddBuiltProject("Library", "");

		Assert.IsTrue(ProjectBuildRecords.WritePendingBuildRecords(app, PendingDirectory, new Dictionary<string, string>(), NullLogger.Instance));
		Assert.IsTrue(ProjectBuildRecords.CompleteBuildRecords(app, PendingDirectory, RecordDirectory, NullLogger.Instance));

		Assert.IsNull(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, NullLogger.Instance));
		Assert.IsFalse(DirectoryReference.Exists(PendingDirectory));
	}

	[TestMethod]
	public void ReferenceIsUpToDateOnceRecordsCopiedForItAreCompleted()
	{
		FileReference app = AddBuiltProject("App", "<ProjectReference Include=\"../Library/Library.csproj\" />");
		FileReference library = AddBuiltProject("Library", "");
		DirectoryReference libraryRecords = DirectoryReference.Combine(_scratchDir, "LibraryRecords");
		DirectoryReference libraryPending = DirectoryReference.Combine(_scratchDir, "LibraryRecords.pending");

		// Left by an earlier prepare
		AddFile("LibraryRecords.pending/Stale.json");

		Assert.IsTrue(ProjectBuildRecords.WritePendingBuildRecords(app, PendingDirectory, new Dictionary<string, string>(), NullLogger.Instance));
		Assert.IsTrue(ProjectBuildRecords.CopyPendingBuildRecords(library, PendingDirectory, libraryPending, NullLogger.Instance));
		Assert.IsFalse(FileReference.Exists(FileReference.Combine(libraryPending, "Stale.json")));
		Assert.IsTrue(ProjectBuildRecords.CompleteBuildRecords(library, libraryPending, libraryRecords, NullLogger.Instance));

		Assert.IsNull(ProjectBuildRecords.FindOutOfDateReason(library, libraryRecords, NullLogger.Instance));
	}

	[TestMethod]
	public void RecordsOfAProjectTheOtherDoesNotReferenceAreNotCopied()
	{
		FileReference app = AddBuiltProject("App", "");
		FileReference other = AddBuiltProject("Other", "");
		DirectoryReference otherPending = DirectoryReference.Combine(_scratchDir, "OtherRecords.pending");

		Assert.IsTrue(ProjectBuildRecords.WritePendingBuildRecords(app, PendingDirectory, new Dictionary<string, string>(), NullLogger.Instance));

		Assert.IsFalse(ProjectBuildRecords.CopyPendingBuildRecords(other, PendingDirectory, otherPending, NullLogger.Instance));
		Assert.IsFalse(DirectoryReference.Exists(otherPending));
	}

	[TestMethod]
	public void RecordsAreNotCopiedIntoTheirOwnDirectory()
	{
		FileReference app = AddBuiltProject("App", "<ProjectReference Include=\"../Library/Library.csproj\" />");
		FileReference library = AddBuiltProject("Library", "");
		Assert.IsTrue(ProjectBuildRecords.WritePendingBuildRecords(app, PendingDirectory, new Dictionary<string, string>(), NullLogger.Instance));

		Assert.ThrowsExactly<ArgumentException>(() => ProjectBuildRecords.CopyPendingBuildRecords(library, PendingDirectory, PendingDirectory, NullLogger.Instance));
		Assert.IsTrue(FileReference.Exists(FileReference.Combine(PendingDirectory, "App.json")));
	}

	[TestMethod]
	public void ChangedSourceOfReferenceIsWhyProjectIsOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "<ProjectReference Include=\"../Library/Library.csproj\" />");
		AddBuiltProject("Library", "");
		RecordBuild(app, () => { });

		// Written after the build, as an edit would be
		FileReference source = FileReference.Combine(_scratchDir, "Library", "LibrarySource.cs");
		FileReference.WriteAllText(source, "class Library { int _field; }");
		File.SetLastWriteTime(source.FullName, DateTime.Now.AddMinutes(1));

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, NullLogger.Instance), "Library.csproj", "LibrarySource.cs");
	}

	[TestMethod]
	public void SourceChangedDuringTheBuildMakesProjectOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "");

		// After the build wrote the assembly
		RecordBuild(app, () =>
		{
			FileReference source = FileReference.Combine(_scratchDir, "App", "AppSource.cs");
			FileReference.WriteAllText(source, "class App { int _field; }");
			File.SetLastWriteTime(source.FullName, DateTime.Now.AddMinutes(1));
		});

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, NullLogger.Instance), "App.csproj", "AppSource.cs");
	}

	[TestMethod]
	public void SourceAddedDuringTheBuildMakesProjectOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "");

		RecordBuild(app, () => AddFile("App/Added.cs"));

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, NullLogger.Instance), "App.csproj", "Added.cs");
	}

	[TestMethod]
	public void SourceDeletedDuringTheBuildMakesProjectOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "");
		AddFile("App/Deleted.cs");

		RecordBuild(app, () => FileReference.Delete(FileReference.Combine(_scratchDir, "App", "Deleted.cs")));

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, NullLogger.Instance), "App.csproj", "Deleted.cs");
	}

	[TestMethod]
	public void MissingRecordOfAReferenceMakesProjectOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "<ProjectReference Include=\"../Library/Library.csproj\" />");
		AddBuiltProject("Library", "");
		RecordBuild(app, () => { });

		FileReference.Delete(FileReference.Combine(RecordDirectory, "Library.json"));

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, NullLogger.Instance), "App.csproj", "Library.csproj");
	}

	[TestMethod]
	public void ChangedImportIsWhyProjectIsOutOfDateWhateverItsWriteTime()
	{
		FileReference app = AddBuiltProject("App", "");
		FileReference import = FileReference.Combine(_scratchDir, "Shared.props");
		FileReference.WriteAllText(import, "<Project />");
		FileReference.WriteAllText(app, FileReference.ReadAllText(app).Replace("<Project>", "<Project>\n  <Import Project=\"../Shared.props\" />", StringComparison.Ordinal));
		RecordBuild(app, () => { });

		// As a sync of an older revision would leave it, older than the build
		FileReference.WriteAllText(import, "<Project><PropertyGroup><DefineConstants>CHANGED</DefineConstants></PropertyGroup></Project>");
		File.SetLastWriteTime(import.FullName, new DateTime(2020, 1, 1));

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, NullLogger.Instance), "App.csproj", "Shared.props");
	}

	[TestMethod]
	public void RebuiltTargetIsNamedByItsPath()
	{
		FileReference app = AddBuiltProject("App", "");
		RecordBuild(app, () => { });

		FileReference target = FileReference.Combine(_scratchDir, "App", "bin", "App.dll");
		FileReference.WriteAllText(target, "rebuilt");
		File.SetLastWriteTime(target.FullName, DateTime.Now.AddMinutes(1));

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, NullLogger.Instance), "App.csproj", Path.Combine("App", "bin", "App.dll"));
	}

	[TestMethod]
	public void ProjectIsUpToDateWhenItsPublishedFilesAreThere()
	{
		FileReference app = AddBuiltProject("App", "");
		RecordBuild(app, () => { });
		Publish("App");

		Assert.IsNull(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, PublishDirectory, NullLogger.Instance));
	}

	[TestMethod]
	public void MissingPublishedFileMakesProjectOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "");
		RecordBuild(app, () => { });
		Publish("App");

		FileReference.Delete(FileReference.Combine(PublishDirectory, "runtimes", "win-x64", "native", "Package.Native.dll"));

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, PublishDirectory, NullLogger.Instance), "runtimes/win-x64/native/Package.Native.dll", PublishDirectory.FullName);
	}

	[TestMethod]
	public void PublishedAssemblyFromAnotherBuildMakesProjectOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "");
		RecordBuild(app, () => { });
		Publish("App");

		FileReference published = FileReference.Combine(PublishDirectory, "App.dll");
		FileReference.WriteAllText(published, "another build");
		File.SetLastWriteTime(published.FullName, DateTime.Now.AddMinutes(1));

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, PublishDirectory, NullLogger.Instance), "App.dll", PublishDirectory.FullName);
	}

	[TestMethod]
	public void MissingPublishedNativeAssetMakesProjectOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "");
		RecordBuild(app, () => { });
		Publish("App");

		FileReference.Delete(FileReference.Combine(PublishDirectory, "NativeOnly.dll"));

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, PublishDirectory, NullLogger.Instance), "NativeOnly.dll", PublishDirectory.FullName);
	}

	[TestMethod]
	public void MissingPublishedRuntimeConfigMakesProjectOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "");
		RecordBuild(app, () => { });
		Publish("App");

		FileReference.Delete(FileReference.Combine(PublishDirectory, "App.runtimeconfig.json"));

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, PublishDirectory, NullLogger.Instance), "App.runtimeconfig.json", PublishDirectory.FullName);
	}

	[TestMethod]
	public void PublishedDepsFileFromAnotherBuildMakesProjectOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "");
		RecordBuild(app, () => { });
		Publish("App");

		// One that doesn't list a package, whose files are then never looked for
		FileReference published = FileReference.Combine(PublishDirectory, "App.deps.json");
		FileReference.WriteAllText(published, """
			{
			  "runtimeTarget": { "name": ".NETCoreApp,Version=v10.0" },
			  "targets": { ".NETCoreApp,Version=v10.0": { "App/1.0.0": { "runtime": { "App.dll": {} } } } }
			}
			""");
		File.SetLastWriteTime(published.FullName, DateTime.Now.AddMinutes(1));
		FileReference.Delete(FileReference.Combine(PublishDirectory, "Package.dll"));

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, PublishDirectory, NullLogger.Instance), "App.deps.json", PublishDirectory.FullName);
	}

	[TestMethod]
	public void PublishedDepsFileWrittenAgainWithTheSameContentIsUpToDate()
	{
		FileReference app = AddBuiltProject("App", "");
		RecordBuild(app, () => { });
		Publish("App");

		File.SetLastWriteTime(FileReference.Combine(PublishDirectory, "App.deps.json").FullName, DateTime.Now.AddMinutes(1));

		Assert.IsNull(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, PublishDirectory, NullLogger.Instance));
	}

	[TestMethod]
	public void ProjectWithoutPublishedDepsFileIsOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "");
		RecordBuild(app, () => { });

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, PublishDirectory, NullLogger.Instance), "App.deps.json", PublishDirectory.FullName);
	}

	[TestMethod]
	public void ProjectWithoutRecordIsOutOfDate()
	{
		FileReference app = AddBuiltProject("App", "");

		AssertReasonNames(ProjectBuildRecords.FindOutOfDateReason(app, RecordDirectory, NullLogger.Instance), "App.csproj");
	}

	private readonly DirectoryReference _scratchDir = new(Path.Combine(Path.GetTempPath(), $"ProjectBuildRecordsTests-{Guid.NewGuid():N}"));

	private DirectoryReference PendingDirectory => DirectoryReference.Combine(_scratchDir, "Pending");

	private DirectoryReference RecordDirectory => DirectoryReference.Combine(_scratchDir, "Records");

	private DirectoryReference PublishDirectory => DirectoryReference.Combine(_scratchDir, "Published");

	/// <summary>
	/// Publishes a project built by <see cref="AddBuiltProject"/> as dotnet publish would: its assembly, deps.json and
	/// runtimeconfig.json, copied with their write times, and the files of the packages its deps.json lists.
	/// </summary>
	/// <param name="name">Name of the project</param>
	private void Publish(string name)
	{
		DirectoryReference.CreateDirectory(PublishDirectory);
		foreach (string fileName in (string[])[$"{name}.dll", $"{name}.deps.json", $"{name}.runtimeconfig.json"])
		{
			FileReference built = FileReference.Combine(_scratchDir, name, "bin", fileName);
			FileReference published = FileReference.Combine(PublishDirectory, fileName);
			File.Copy(built.FullName, published.FullName, true);
			File.SetLastWriteTime(published.FullName, File.GetLastWriteTime(built.FullName));
		}
		AddFile("Published/Package.dll");
		AddFile("Published/runtimes/win-x64/native/Package.Native.dll");
		AddFile("Published/NativeOnly.dll");
	}

	/// <summary>
	/// Writes a project's build records as the scripts do around a build: pending ones before it, completed after it.
	/// </summary>
	/// <param name="project">The project file</param>
	/// <param name="duringBuild">What changes while the project is built</param>
	private void RecordBuild(FileReference project, Action duringBuild)
	{
		Assert.IsTrue(ProjectBuildRecords.WritePendingBuildRecords(project, PendingDirectory, new Dictionary<string, string>(), NullLogger.Instance));
		duringBuild();
		Assert.IsTrue(ProjectBuildRecords.CompleteBuildRecords(project, PendingDirectory, RecordDirectory, NullLogger.Instance));
	}

	/// <summary>
	/// Writes a project as its build would leave it: the project file, which compiles every .cs file beside it, a
	/// source file named after the project, such as AppSource.cs, and under bin, the assembly it builds, with a
	/// runtimeconfig.json and a deps.json listing the assemblies and native libraries of packages it uses.
	/// </summary>
	/// <param name="name">Name of the project, and of its directory under the scratch directory</param>
	/// <param name="items">Other items of the project, such as project references</param>
	/// <returns>The project file</returns>
	private FileReference AddBuiltProject(string name, string items)
	{
		// A target framework that is built directly, since the references of a project that isn't are left to its build
		FileReference project = FileReference.Combine(_scratchDir, name, $"{name}.csproj");
		DirectoryReference.CreateDirectory(project.Directory);
		FileReference.WriteAllText(project, $"""
			<Project>
			  <PropertyGroup>
			    <TargetFramework>net10.0</TargetFramework>
			    <TargetPath>$(MSBuildProjectDirectory)/bin/{name}.dll</TargetPath>
			  </PropertyGroup>
			  <ItemGroup>
			    <Compile Include="*.cs" />
			    {items}
			  </ItemGroup>
			</Project>
			""");
		FileReference.WriteAllText(FileReference.Combine(project.Directory, $"{name}Source.cs"), $"class {name} {{ }}");
		AddFile($"{name}/bin/{name}.dll");
		AddFile($"{name}/bin/{name}.runtimeconfig.json");
		FileReference.WriteAllText(FileReference.Combine(project.Directory, "bin", $"{name}.deps.json"), $$"""
			{
			  "runtimeTarget": { "name": ".NETCoreApp,Version=v10.0" },
			  "targets": {
			    ".NETCoreApp,Version=v10.0": {
			      "{{name}}/1.0.0": { "dependencies": { "Package": "1.0.0", "NativePackage": "1.0.0" }, "runtime": { "{{name}}.dll": {} } },
			      "Package/1.0.0": {
			        "runtime": { "lib/net10.0/Package.dll": {} },
			        "runtimeTargets": { "runtimes/win-x64/native/Package.Native.dll": { "rid": "win-x64", "assetType": "native" } }
			      },
			      "NativePackage/1.0.0": { "native": { "runtimes/win-x64/native/NativeOnly.dll": {} } }
			    }
			  }
			}
			""");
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
	/// Checks that there is a reason a project is out of date, and that it names each of the given files, without
	/// depending on how it is worded.
	/// </summary>
	/// <param name="reason">The reason</param>
	/// <param name="names">Files, or paths of files, the reason must name</param>
	private static void AssertReasonNames(string? reason, params string[] names)
	{
		Assert.IsNotNull(reason);
		foreach (string name in names)
		{
			StringAssert.Contains(reason, name, StringComparison.Ordinal);
		}
	}
}
