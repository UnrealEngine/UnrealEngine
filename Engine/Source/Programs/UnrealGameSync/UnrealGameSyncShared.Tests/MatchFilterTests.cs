// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using EpicGames.Core;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// MatchFilter runs once per p4 have record, twice per file, inside the workspace reconcile's
	/// Parallel.ForEach, so it takes the workspace relative path by slicing rather than through
	/// FileReference.MakeRelativeTo. The agreement between the two is pinned here rather than assumed,
	/// because that equivalence is the whole basis for the replacement.
	/// </summary>
	public class MatchFilterTests
	{
		/// <summary>
		/// The filesystem root of the machine running the test, so the root directory case stays
		/// meaningful on Windows ("D:\") and on Mac and Linux ("/").
		/// </summary>
		static readonly string s_filesystemRoot = Path.GetPathRoot(Directory.GetCurrentDirectory())!;

		/// <summary>
		/// The filesystem root without its trailing separator, for building sibling paths by joining.
		/// On Windows this is "D:", on Mac and Linux it is empty and supplies the leading separator.
		/// </summary>
		static string RootWithoutSeparator => s_filesystemRoot.TrimEnd(Path.DirectorySeparatorChar);

		static string WorkspacePath => Path.Combine(s_filesystemRoot, "Branch");

		static DirectoryReference WorkspaceRoot => new DirectoryReference(WorkspacePath);

		static string Combine(params string[] fragments) => String.Join(Path.DirectorySeparatorChar, fragments);

		/// <summary>
		/// Workspace roots and files under them, covering every shape the reconcile can produce.
		/// </summary>
		public static TheoryData<string, string> ContainedPaths()
		{
			string workspace = WorkspacePath;
			string longName = new string('a', 96);

			return new TheoryData<string, string>
			{
				// The ordinary case: a file a few directories under the workspace root.
				{ workspace, Combine(workspace, "Project", "Project.uproject") },
				// Directly in the root, so the relative path is a bare filename.
				{ workspace, Combine(workspace, "GenerateProjectFiles.bat") },
				// The workspace is the filesystem root itself, which keeps its trailing separator.
				{ s_filesystemRoot, Combine(RootWithoutSeparator, "Engine", "Build", "Build.version") },
				// p4 have can report a different case to the one the workspace root was configured with.
				{ workspace.ToUpperInvariant(), Combine(workspace, "Engine", "Binaries", "Win64", "UnrealEditor.exe") },
				{ workspace.ToLowerInvariant(), Combine(workspace, "Engine", "Binaries", "Win64", "UnrealEditor.exe") },
				// Past the 512 character stackalloc buffer MakeRelativeTo builds into, which is where
				// the reconcile reached the pooled growth path.
				{ workspace, Combine(workspace, longName, longName, longName, longName, longName, longName, "Deep.uasset") },
				// A path equal to the root. Not reachable from a have record, but the method is public.
				{ workspace, workspace },
			};
		}

		[Theory]
		[MemberData(nameof(ContainedPaths))]
		public void RelativePathAgreesWithMakeRelativeTo(string rootPath, string filePath)
		{
			DirectoryReference root = new DirectoryReference(rootPath);
			FileReference file = new FileReference(filePath);

			// The suffix logic is only reached under this guard, so a case that does not satisfy it proves nothing.
			Assert.True(file.IsUnderDirectory(root));
			Assert.Equal(file.MakeRelativeTo(root), WorkspaceUpdate.GetWorkspaceRelativePath(root, file));
		}

		[Fact]
		public void RelativePathIsTheSuffixAfterTheRoot()
		{
			DirectoryReference root = WorkspaceRoot;
			FileReference file = FileReference.Combine(root, "Engine", "Build", "Build.version");

			Assert.Equal(Combine("Engine", "Build", "Build.version"), WorkspaceUpdate.GetWorkspaceRelativePath(root, file));
		}

		/// <summary>
		/// Paths outside the workspace have no relative form here, and must report that rather than return a
		/// suffix taken from the wrong offset. A sibling workspace shares a prefix with the root but diverges
		/// mid-segment, which is the shape a plain StartsWith would accept.
		/// </summary>
		[Theory]
		[MemberData(nameof(UncontainedPaths))]
		public void PathsOutsideTheWorkspaceHaveNoRelativePath(string rootPath, string filePath)
		{
			DirectoryReference root = new DirectoryReference(rootPath);
			FileReference file = new FileReference(filePath);

			Assert.False(file.IsUnderDirectory(root));
			Assert.Null(WorkspaceUpdate.GetWorkspaceRelativePath(root, file));
		}

		public static TheoryData<string, string> UncontainedPaths()
		{
			string workspace = WorkspacePath;

			return new TheoryData<string, string>
			{
				// A sibling workspace whose name extends the root's last segment.
				{ workspace, Combine(RootWithoutSeparator, "Branch_Release", "Engine", "Build", "Build.version") },
				// An unrelated directory alongside it.
				{ workspace, Combine(RootWithoutSeparator, "OtherBranch", "Engine", "Build", "Build.version") },
				// A path shorter than the root, which a fixed offset would have reported as ".".
				{ workspace, Combine(RootWithoutSeparator, "a.txt") },
				// The workspace's own parent.
				{ workspace, Combine(RootWithoutSeparator, "Build.version") },
			};
		}

		/// <summary>
		/// A have record's path is built the way the reconcile builds it, with the normalizing FileReference
		/// constructor. Should p4 ever report a path containing "..", Path.GetFullPath resolves it before
		/// anything looks at containment, so the file lands outside the workspace, no relative path is produced
		/// and the file is kept. A file outside the root can never be selected for removal, because both the
		/// sync paths filter and the user filter report a match for it.
		/// </summary>
		[Fact]
		public void HaveRecordPathsWithDotDotResolveAndAreKept()
		{
			DirectoryReference root = WorkspaceRoot;
			ProjectInfo project = CreateProject(root);

			// As WorkspaceUpdate does: new FileReference(haveFile.Path).
			FileReference fromHaveRecord = new FileReference(Combine(root.FullName, "..", "..", "Engine", "x.cpp"));

			Assert.DoesNotContain("..", fromHaveRecord.FullName);
			Assert.False(fromHaveRecord.IsUnderDirectory(root));
			Assert.Null(WorkspaceUpdate.GetWorkspaceRelativePath(root, fromHaveRecord));

			FileFilter syncPaths = new FileFilter(FileFilterType.Exclude);
			syncPaths.Include("/...");
			FileFilter userFilter = new FileFilter(FileFilterType.Exclude);

			// The reconcile removes a file only when it matches the sync paths and not the user filter.
			bool selectedForRemoval = WorkspaceUpdate.MatchFilter(project, fromHaveRecord, syncPaths)
				&& !WorkspaceUpdate.MatchFilter(project, fromHaveRecord, userFilter);
			Assert.False(selectedForRemoval);
		}

		/// <summary>
		/// IsUnderDirectory is a string comparison and does no normalization, so a full path that still
		/// contains ".." is accepted even though it resolves outside the workspace. The reconcile cannot
		/// produce one - FileReference(string) runs Path.GetFullPath, which collapses them - but the
		/// equivalence with MakeRelativeTo must hold even here, because that is the whole basis for
		/// replacing it. Both return the tail verbatim, so behaviour is identical either way.
		/// </summary>
		[Fact]
		public void UnnormalizedPathsMatchMakeRelativeToExactly()
		{
			DirectoryReference root = WorkspaceRoot;

			// The normalizing constructor cannot carry "..", so build the pathological case explicitly.
			FileReference escaping = new FileReference(Combine(root.FullName, "..", "..", "Engine", "x.cpp"), FileReference.Sanitize.None);
			Assert.True(escaping.IsUnderDirectory(root));

			Assert.Equal(escaping.MakeRelativeTo(root), WorkspaceUpdate.GetWorkspaceRelativePath(root, escaping));
			Assert.Equal(Combine("..", "..", "Engine", "x.cpp"), WorkspaceUpdate.GetWorkspaceRelativePath(root, escaping));

			// And confirm the reconcile's own constructor does collapse it, so a have record never gets here.
			Assert.DoesNotContain("..", new FileReference(Combine(root.FullName, "..", "..", "Engine", "x.cpp")).FullName);
		}

		[Fact]
		public void FilesOutsideTheWorkspaceAreKept()
		{
			DirectoryReference root = WorkspaceRoot;
			FileReference outside = new FileReference(Combine(RootWithoutSeparator, "OtherBranch", "Engine", "Build", "Build.version"));

			ProjectInfo project = CreateProject(root);

			// The filter is never consulted for a file outside the root, so it cannot select it for removal
			// however aggressively it excludes.
			FileFilter excludeEverything = new FileFilter(FileFilterType.Exclude);
			Assert.True(WorkspaceUpdate.MatchFilter(project, outside, excludeEverything));
		}

		[Fact]
		public void MatchFilterAppliesTheFilterToTheRelativePath()
		{
			DirectoryReference root = WorkspaceRoot;
			ProjectInfo project = CreateProject(root);

			FileFilter filter = new FileFilter(FileFilterType.Exclude);
			filter.Include("/Engine/...");

			Assert.True(WorkspaceUpdate.MatchFilter(project, FileReference.Combine(root, "Engine", "Build", "Build.version"), filter));
			Assert.False(WorkspaceUpdate.MatchFilter(project, FileReference.Combine(root, "Project", "Project.uproject"), filter));
		}

		/// <summary>
		/// The reconcile matches every have record in parallel, which is the only condition under which the
		/// faults in MakeRelativeTo were ever seen, so the replacement is exercised the same way.
		/// </summary>
		[Fact]
		public void RelativePathIsStableUnderParallelUse()
		{
			DirectoryReference root = WorkspaceRoot;
			string longName = new string('a', 96);

			List<FileReference> files = Enumerable.Range(0, 50000)
				.Select(index => (index % 4 == 0)
					? FileReference.Combine(root, longName, longName, longName, longName, longName, longName, $"Deep{index}.uasset")
					: FileReference.Combine(root, "Project", "Content", $"Asset{index}.uasset"))
				.ToList();

			Dictionary<FileReference, string> expected = files.ToDictionary(file => file, file => file.MakeRelativeTo(root));

			Parallel.ForEach(files, file =>
			{
				Assert.Equal(expected[file], WorkspaceUpdate.GetWorkspaceRelativePath(root, file));
			});
		}

		static ProjectInfo CreateProject(DirectoryReference localRootPath)
		{
			return new ProjectInfo(
				localRootPath,
				"test_client",
				"",
				"/Project/Project.uproject",
				FileReference.Combine(localRootPath, "Project", "Project.uproject").FullName,
				"//Depot/Branch",
				"//Depot/Branch/Project/Project.uproject",
				false);
		}
	}
}
