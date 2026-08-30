// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class PerforceProjectContextSourceTests
	{
		[Theory]
		[InlineData("client", "sam", "HOST", "sam", "HOST", true)]
		[InlineData("client", "sam", "", "sam", "HOST", true)]
		[InlineData("client", "sam", "OTHER", "sam", "HOST", false)]
		[InlineData("client", "other", "HOST", "sam", "HOST", false)]
		[InlineData("", "sam", "HOST", "sam", "HOST", false)]
		public void ClientEligibilityRequiresValidIdentityOwnerAndHost(
			string clientName,
			string owner,
			string host,
			string currentUser,
			string currentHost,
			bool expected)
		{
			Assert.Equal(expected, PerforceProjectContextSource.IsClientEligible(
				clientName,
				owner,
				host,
				currentUser,
				currentHost,
				isCaseSensitive: false));
		}

		[Fact]
		public void RelativeProjectPathRejectsFilesOutsideWorkspaceRoot()
		{
			string workspaceRoot = Path.Combine(Path.GetTempPath(), "Workspace");
			string outsideProject = Path.Combine(Path.GetTempPath(), "Other", "Game.uproject");

			Assert.False(PerforceProjectContextSource.TryGetRelativeProjectPath(workspaceRoot, outsideProject, out _));
		}

		[Fact]
		public void RelativeProjectPathUsesPortableSeparators()
		{
			string workspaceRoot = Path.Combine(Path.GetTempPath(), "Workspace");
			string projectFile = Path.Combine(workspaceRoot, "Game", "Game.uproject");

			Assert.True(PerforceProjectContextSource.TryGetRelativeProjectPath(workspaceRoot, projectFile, out string? relativePath));
			Assert.Equal("Game/Game.uproject", relativePath);
		}

		[Fact]
		public void RelativeProjectPathUsesConfiguredLocalCaseSemantics()
		{
			string workspaceRoot = Path.Combine(Path.GetTempPath(), "MixedCaseWorkspace");
			string projectFile = Path.Combine(workspaceRoot.ToLowerInvariant(), "Game", "Game.uproject");
			bool caseInsensitive = ProjectContextPath.Comparer.Equals("Root", "root");

			bool result = PerforceProjectContextSource.TryGetRelativeProjectPath(workspaceRoot, projectFile, out string? relativePath);

			Assert.Equal(caseInsensitive, result);
			Assert.Equal(caseInsensitive ? "Game/Game.uproject" : null, relativePath);
		}

		[Fact]
		public void ProjectRecordsRequireMappedHaveNonDeletedExistingFiles()
		{
			string workspaceRoot = Path.Combine(Path.GetTempPath(), "Workspace");
			string projectFile = Path.Combine(workspaceRoot, "Game", "Game.uproject");
			string outsideProject = Path.Combine(Path.GetTempPath(), "Outside", "Outside.uproject");
			HashSet<string> existingFiles = new HashSet<string>(LocalPathComparer) { projectFile, outsideProject };
			FStatRecord[] records =
			{
				CreateRecord(projectFile, "//Depot/Main/Game/Game.uproject"),
				CreateRecord(projectFile, "//Overlay/Game/Game.uproject"),
				CreateRecord(projectFile, "//Depot/Main/Game/Deleted.uproject", FileAction.Delete),
				CreateRecord(projectFile, "//Depot/Main/Game/Moved.uproject", FileAction.MoveDelete),
				CreateRecord(outsideProject, "//Depot/Main/Outside/Outside.uproject"),
				new FStatRecord { ClientFile = projectFile },
				CreateRecord(Path.Combine(workspaceRoot, "Missing", "Missing.uproject"), "//Depot/Main/Missing/Missing.uproject")
			};

			IReadOnlyList<PerforceProjectRecord> projects = PerforceProjectContextSource.SelectProjectRecords(
				workspaceRoot,
				records,
				path => existingFiles.Contains(path));

			Assert.Equal(FStatOptions.OnlyMapped | FStatOptions.OnlyHave, PerforceProjectContextSource.ProjectFStatOptions);
			Assert.Equal(2, projects.Count);
			Assert.Contains(projects, x => x.DepotFile == "//Depot/Main/Game/Game.uproject");
			Assert.Contains(projects, x => x.DepotFile == "//Overlay/Game/Game.uproject");
		}

		[Fact]
		public void ProjectRecordsUnescapePerforceLocalPaths()
		{
			string workspaceRoot = Path.Combine(Path.GetTempPath(), "Workspace@User");
			string projectFile = Path.Combine(workspaceRoot, "Game#One", "Game.uproject");
			FStatRecord record = CreateRecord(PerforceUtils.EscapePath(projectFile), "//Depot/Main/Game%23One/Game.uproject");

			PerforceProjectRecord project = Assert.Single(PerforceProjectContextSource.SelectProjectRecords(
				workspaceRoot,
				new[] { record },
				path => path == projectFile));

			Assert.Equal(projectFile, project.ProjectFile);
		}

		[Fact]
		public void ProjectRecordsUseActualOnDiskCasingOnWindows()
		{
			string testRoot = Path.Combine(Path.GetTempPath(), $"ToolboxProjectContext-{Guid.NewGuid():N}");
			string workspaceRoot = Path.Combine(testRoot, "MixedCaseWorkspace");
			string projectFile = Path.Combine(workspaceRoot, "MixedCaseProject", "MixedCase.uproject");
			Directory.CreateDirectory(Path.GetDirectoryName(projectFile)!);
			File.WriteAllText(projectFile, String.Empty);

			try
			{
				string reportedProjectFile = OperatingSystem.IsWindows() ? projectFile.ToLowerInvariant() : projectFile;
				string expectedProjectFile = OperatingSystem.IsWindows()
					? FileReference.FindCorrectCase(new FileReference(projectFile)).FullName
					: Path.GetFullPath(projectFile);

				PerforceProjectRecord project = Assert.Single(PerforceProjectContextSource.SelectProjectRecords(
					workspaceRoot,
					new[] { CreateRecord(reportedProjectFile, "//Depot/Main/MixedCaseProject/MixedCase.uproject") },
					File.Exists));

				Assert.Equal(expectedProjectFile, project.ProjectFile);
			}
			finally
			{
				Directory.Delete(testRoot, recursive: true);
			}
		}

		[Fact]
		public void WorkspaceEntryProjectsPreserveRootAndImmediateProjectsOnly()
		{
			string workspaceRoot = Path.Combine(Path.GetTempPath(), "Workspace");
			string rootProject = Path.Combine(workspaceRoot, "Root.uproject");
			string entryProject = Path.Combine(workspaceRoot, "Game", "Game.uproject");
			string nestedProject = Path.Combine(workspaceRoot, "Game", "Plugins", "Tests", "Test.uproject");
			FStatRecord[] records =
			{
				CreateRecord(rootProject, "//Depot/Main/Root.uproject"),
				CreateRecord(entryProject, "//Depot/Main/Game/Game.uproject"),
				CreateRecord(nestedProject, "//Depot/Main/Game/Plugins/Tests/Test.uproject")
			};

			IReadOnlyList<PerforceProjectRecord> projects = PerforceProjectContextSource.SelectProjectRecords(
				workspaceRoot,
				records,
				_ => true);

			Assert.Equal(2, projects.Count);
			Assert.Contains(projects, x => x.ProjectFile == rootProject);
			Assert.Contains(projects, x => x.ProjectFile == entryProject);
		}

		[Fact]
		public void ProjectHaveRecordsPreserveDistinctDepotMappings()
		{
			HaveRecord[] records =
			{
				new HaveRecord { DepotFile = "//Depot/Main/Game/Game.uproject" },
				new HaveRecord { DepotFile = "//depot/main/game/game.uproject" },
				new HaveRecord { DepotFile = "//Overlay/Game/Game.uproject" }
			};

			IReadOnlyList<string> depotFiles = PerforceProjectContextSource.SelectHaveDepotFiles(records, StringComparer.OrdinalIgnoreCase);

			Assert.Equal(2, depotFiles.Count);
			Assert.Contains("//Depot/Main/Game/Game.uproject", depotFiles);
			Assert.Contains("//Overlay/Game/Game.uproject", depotFiles);
		}

		[Theory]
		[InlineData(0, 0)]
		[InlineData(1, 1)]
		[InlineData(2, 2)]
		public void BranchMarkerRequiresExactlyOneMappedDepotRecord(int mappingCount, int expectedStatus)
		{
			List<FStatRecord> records = Enumerable.Range(0, mappingCount)
				.Select(index => new FStatRecord
				{
					DepotFile = $"//Depot/Main{index}/Engine/Build/Build.version",
					IsMapped = true
				})
				.ToList();

			PerforceBranchMapping mapping = PerforceProjectContextSource.ResolveBranchMapping(records, StringComparer.Ordinal);
			PerforceBranchMappingStatus expected = (PerforceBranchMappingStatus)expectedStatus;

			Assert.Equal(expected, mapping.Status);
			if (expected == PerforceBranchMappingStatus.Mapped)
			{
				Assert.Equal(records[0].DepotFile, mapping.DepotFile);
			}
			else
			{
				Assert.Null(mapping.DepotFile);
			}
		}

		[Fact]
		public void BatchedBranchRecordsUseClosestMappedMarker()
		{
			string workspaceRoot = Path.Combine(Path.GetTempPath(), "Workspace@User");
			string closestMarker = Path.Combine(workspaceRoot, "Game", "Engine", "Build", "Build.version");
			string rootMarker = Path.Combine(workspaceRoot, "Engine", "Build", "Build.version");
			FStatRecord[] records =
			{
				new FStatRecord
				{
					ClientFile = PerforceUtils.EscapePath(rootMarker),
					DepotFile = "//Depot/Main/Engine/Build/Build.version",
					IsMapped = true
				}
			};

			PerforceBranchMapping mapping = PerforceProjectContextSource.ResolveBranchMapping(
				new[] { closestMarker, rootMarker },
				records,
				LocalPathComparer,
				StringComparer.OrdinalIgnoreCase);

			Assert.Equal(PerforceBranchMappingStatus.Mapped, mapping.Status);
			Assert.Equal(rootMarker, mapping.MarkerFile);
			Assert.Equal("//Depot/Main/Engine/Build/Build.version", mapping.DepotFile);
		}

		[Fact]
		public void LocalFileSpecsEscapePerforceReservedCharacters()
		{
			string marker = Path.Combine(Path.GetTempPath(), "Workspace@User%Name", "Engine#One", "Build", "Build*.version");

			string fileSpec = Assert.Single(PerforceProjectContextSource.CreateLocalFileSpecs(new[] { marker, marker }, LocalPathComparer));

			Assert.Equal(PerforceUtils.EscapePath(marker), fileSpec);
		}

		[Fact]
		public void ClientSpecificInfoProvidesEffectiveRoot()
		{
			string altRoot = Path.Combine(Path.GetTempPath(), "AltRoot");
			InfoRecord info = new InfoRecord { ClientRoot = altRoot };

			Assert.True(PerforceProjectContextSource.TryGetClientRoot(info, _ => true, out string? rootDirectory, out string? issue, out bool issueIsTransient));
			Assert.Equal(Path.GetFullPath(altRoot), rootDirectory);
			Assert.Null(issue);
			Assert.False(issueIsTransient);
		}

		[Fact]
		public void ClientSpecificRootUsesActualOnDiskCasingOnWindows()
		{
			string testRoot = Path.Combine(Path.GetTempPath(), $"ToolboxProjectContext-{Guid.NewGuid():N}");
			string actualRoot = Path.Combine(testRoot, "MixedCaseWorkspace");
			Directory.CreateDirectory(actualRoot);

			try
			{
				string reportedRoot = OperatingSystem.IsWindows() ? actualRoot.ToLowerInvariant() : actualRoot;
				string expectedRoot = OperatingSystem.IsWindows()
					? DirectoryReference.FindCorrectCase(new DirectoryReference(actualRoot)).FullName
					: Path.GetFullPath(actualRoot);
				InfoRecord info = new InfoRecord { ClientRoot = reportedRoot };

				Assert.True(PerforceProjectContextSource.TryGetClientRoot(info, Directory.Exists, out string? rootDirectory, out string? issue, out bool issueIsTransient));
				Assert.Equal(expectedRoot, rootDirectory);
				Assert.Null(issue);
				Assert.False(issueIsTransient);
			}
			finally
			{
				Directory.Delete(testRoot, recursive: true);
			}
		}

		[Fact]
		public void ClientSpecificInfoRequestsEffectiveRoot()
		{
			Assert.Equal(InfoOptions.None, PerforceProjectContextSource.ClientInfoOptions);
		}

		[Fact]
		public void WorkspaceCandidateUsesBoundClientStreamSnapshot()
		{
			ClientsRecord listedClient = (ClientsRecord)Activator.CreateInstance(typeof(ClientsRecord), nonPublic: true)!;
			listedClient.Name = "client-main";
			listedClient.Stream = "//Depot/Listed";

			PerforceWorkspaceCandidate candidate = PerforceProjectContextSource.CreateWorkspaceCandidate(
				listedClient,
				Path.Combine(Path.GetTempPath(), "Workspace"),
				"//Depot/Bound",
				Array.Empty<PerforceProjectCandidate>());

			Assert.Equal("//Depot/Bound", candidate.Stream);
		}

		[Fact]
		public void MissingClientSpecificRootFromPerforceInfoProducesPermanentWorkspaceIssue()
		{
			InfoRecord info = new InfoRecord();

			Assert.False(PerforceProjectContextSource.TryGetClientRoot(info, _ => true, out string? rootDirectory, out string? issue, out bool issueIsTransient));
			Assert.Null(rootDirectory);
			Assert.Equal("The client does not define a local root.", issue);
			Assert.False(issueIsTransient);
		}

		[Fact]
		public void InvalidClientSpecificRootProducesPermanentWorkspaceIssue()
		{
			InfoRecord info = new InfoRecord { ClientRoot = "\0" };

			Assert.False(PerforceProjectContextSource.TryGetClientRoot(info, _ => true, out string? rootDirectory, out string? issue, out bool issueIsTransient));
			Assert.Null(rootDirectory);
			Assert.Equal("The client root is invalid.", issue);
			Assert.False(issueIsTransient);
		}

		[Fact]
		public void OverlongClientSpecificRootProducesPermanentWorkspaceIssue()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows path length validation.");
			InfoRecord info = new InfoRecord { ClientRoot = "C:\\" + new string('a', 32768) };

			Assert.False(PerforceProjectContextSource.TryGetClientRoot(info, _ => true, out string? rootDirectory, out string? issue, out bool issueIsTransient));
			Assert.Null(rootDirectory);
			Assert.Equal("The client root is invalid.", issue);
			Assert.False(issueIsTransient);
		}

		[Fact]
		public void MissingClientSpecificRootProducesPermanentWorkspaceIssue()
		{
			InfoRecord info = new InfoRecord { ClientRoot = Path.Combine(Path.GetTempPath(), "UnmountedWorkspace") };

			Assert.False(PerforceProjectContextSource.TryGetClientRoot(info, _ => false, out string? rootDirectory, out string? issue, out bool issueIsTransient));
			Assert.Null(rootDirectory);
			Assert.Equal("The client root does not exist locally.", issue);
			Assert.False(issueIsTransient);
		}

		[Theory]
		[InlineData(PerforceGenericCode.Client, false)]
		[InlineData(PerforceGenericCode.Comm, true)]
		public void ClientInspectionPerforceErrorsClassifyTransientState(PerforceGenericCode genericCode, bool expectedTransient)
		{
			PerforceError error = (PerforceError)Activator.CreateInstance(typeof(PerforceError), nonPublic: true)!;
			error.Data = "client inspection failed";
			error.Generic = genericCode;
			PerforceException exception = new PerforceException(error);

			Assert.Equal(expectedTransient, PerforceProjectContextSource.IsTransientClientInspectionFailure(exception));
		}

		[Fact]
		public void UnexpectedClientInspectionErrorsRemainTransient()
		{
			Assert.True(PerforceProjectContextSource.IsTransientClientInspectionFailure(new IOException("network failure")));
		}

		[Fact]
		public async Task DiscoveryPropagatesCancellation()
		{
			PerforceProjectContextSource source = new PerforceProjectContextSource(NullLogger<PerforceProjectContextSource>.Instance);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => source.DiscoverAsync(new PerforceSettings("server:1666", "user"), cancellation.Token));
		}

		static StringComparer LocalPathComparer => ProjectContextPath.Comparer;

		static FStatRecord CreateRecord(string clientFile, string depotFile, FileAction headAction = default)
		{
			return new FStatRecord
			{
				ClientFile = clientFile,
				DepotFile = depotFile,
				HeadAction = headAction
			};
		}
	}
}
