// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using OpenTelemetry.Trace;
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

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => source.DiscoverAsync(new PerforceSettings("server:1666", "user"), default, cancellation.Token));
		}

		[Theory]
		[InlineData("//Depot/Bound")]
		[InlineData(null)]
		public async Task DiscoveryUsesClientInfoStreamWithoutFetchingClientSpec(string? stream)
		{
			using DiscoveryServer server = new DiscoveryServer(1) { Stream = stream };
			PerforceDiscoveryResult result = await server.Source.DiscoverAsync(server.Settings, default, default);

			Assert.False(result.TimedOut);
			Assert.Empty(result.Issues);
			Assert.Equal(stream, Assert.Single(result.Workspaces).Stream);
			Assert.DoesNotContain(server.Commands, command => command == "client");
			Assert.Equal(0, server.ActiveConnections);
		}

		[Fact]
		public async Task DiscoveryOverlapsWorkspaceRequestsWithoutExceedingFourConnections()
		{
			using DiscoveryServer server = new DiscoveryServer(8);
			TaskCompletionSource firstFourStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int started = 0;
			server.BeforeClientInfoAsync = async (_, token) =>
			{
				if (Interlocked.Increment(ref started) == 4)
				{
					firstFourStarted.TrySetResult();
				}
				await release.Task.WaitAsync(token);
			};

			Task<PerforceDiscoveryResult> discovery = server.Source.DiscoverAsync(server.Settings, default, default);
			try
			{
				await firstFourStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.False(discovery.IsCompleted);
			}
			finally
			{
				release.TrySetResult();
				await discovery.WaitAsync(TimeSpan.FromSeconds(5));
			}
			PerforceDiscoveryResult result = await discovery.WaitAsync(TimeSpan.FromSeconds(5));

			Assert.False(result.TimedOut);
			Assert.Empty(result.Issues);
			Assert.Equal(4, server.PeakConnections);
			Assert.Equal(0, server.ActiveConnections);
			Assert.Equal(Enumerable.Range(0, 8).Select(index => $"client-{index}"), result.Workspaces.Select(workspace => workspace.ClientName));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task TimeoutRetainsCompletedWorkspacesButCallerCancellationStillStopsDiscovery(bool cancelCaller)
		{
			using DiscoveryServer server = new DiscoveryServer(8);
			using CancellationTokenSource timeout = new CancellationTokenSource();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			TaskCompletionSource completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			server.BeforeClientInfoAsync = (client, token) => client == "client-0" ? Task.CompletedTask : Task.Delay(Timeout.Infinite, token);
			server.ClientDisposed = client =>
			{
				if (client == "client-0")
				{
					completed.TrySetResult();
				}
			};

			Task<PerforceDiscoveryResult> discovery = server.Source.DiscoverAsync(server.Settings, timeout.Token, cancellation.Token);
			try
			{
				await completed.Task.WaitAsync(TimeSpan.FromSeconds(5));
				if (cancelCaller)
				{
					await cancellation.CancelAsync();
					await Assert.ThrowsAnyAsync<OperationCanceledException>(() => discovery.WaitAsync(TimeSpan.FromSeconds(5)));
				}
				else
				{
					await timeout.CancelAsync();
					PerforceDiscoveryResult result = await discovery.WaitAsync(TimeSpan.FromSeconds(5));
					Assert.True(result.TimedOut);
					Assert.Equal(8, result.EligibleWorkspaceCount);
					Assert.Equal("client-0", Assert.Single(result.Workspaces).ClientName);
					Assert.Empty(result.Issues);
				}
				Assert.Equal(0, server.ActiveConnections);
			}
			finally
			{
				await cancellation.CancelAsync();
				try
				{
					await discovery.WaitAsync(TimeSpan.FromSeconds(5));
				}
				catch (OperationCanceledException)
				{
				}
			}
		}

		sealed class DiscoveryServer : IDisposable
		{
			readonly int _clientCount;
			readonly object _lockObject = new object();
			readonly string _root = Path.Combine(Path.GetTempPath(), "ToolboxDiscovery-" + Guid.NewGuid().ToString("N"));
			public PerforceSettings Settings { get; } = new PerforceSettings("server:1666", "user");
			public PerforceProjectContextSource Source { get; }
			public ConcurrentQueue<string> Commands { get; } = new ConcurrentQueue<string>();
			public Func<string, CancellationToken, Task> BeforeClientInfoAsync { get; set; } = (_, _) => Task.CompletedTask;
			public Action<string>? ClientDisposed { get; set; }
			public string? Stream { get; set; } = "//Depot/Bound";
			public int ActiveConnections { get; private set; }
			public int PeakConnections { get; private set; }
			string ProjectFile => Path.Combine(_root, "Game.uproject");
			string MarkerFile => Path.Combine(_root, "Engine", "Build", "Build.version");

			public DiscoveryServer(int clientCount)
			{
				_clientCount = clientCount;
				Directory.CreateDirectory(Path.GetDirectoryName(MarkerFile)!);
				File.WriteAllText(ProjectFile, String.Empty);
				File.WriteAllText(MarkerFile, String.Empty);
				Source = new PerforceProjectContextSource(NullLogger<PerforceProjectContextSource>.Instance, settings =>
				{
					if (settings.ClientName != null)
					{
						lock (_lockObject)
						{
							ActiveConnections++;
							PeakConnections = Math.Max(PeakConnections, ActiveConnections);
						}
					}
					return Task.FromResult<IPerforceConnection>(new DiscoveryConnection(this, settings));
				});
			}

			public void Dispose() => Directory.Delete(_root, recursive: true);

			void DisposeClient(string? client)
			{
				if (client != null)
				{
					lock (_lockObject)
					{
						ActiveConnections--;
					}
					ClientDisposed?.Invoke(client);
				}
			}

			async Task<byte[]> ReadCommandAsync(string? client, string command, IReadOnlyList<string>? files, CancellationToken token)
			{
				token.ThrowIfCancellationRequested();
				Commands.Enqueue(command);
				switch (command)
				{
					case "info":
						if (client != null)
						{
							await BeforeClientInfoAsync(client, token);
						}
						return Record(("userName", "user"), ("clientHost", "HOST"), ("ServerID", "server-id"),
							("clientRoot", _root), ("clientStream", Stream), ("caseHandling", "insensitive"));
					case "clients":
						return Enumerable.Range(0, _clientCount).SelectMany(index => Record(
							("client", $"client-{index}"), ("Owner", "user"), ("Host", "HOST"), ("Root", _root),
							("Update", "0"), ("Access", "0"), ("Options", "noallwrite noclobber nocompress unlocked nomodtime normdir"),
							("SubmitOptions", "submitunchanged"), ("LineEnd", "local"), ("Stream", "//Depot/Listed"))).ToArray();
					case "have":
						return Record(("depotFile", "//Depot/Bound/Game.uproject"), ("clientFile", $"//{client}/Game.uproject"),
							("path", ProjectFile), ("haveRev", "1"));
					case "fstat":
						bool isProject = files?.Contains("//Depot/Bound/Game.uproject") == true;
						return Record(("depotFile", isProject ? "//Depot/Bound/Game.uproject" : "//Depot/Bound/Engine/Build/Build.version"),
							("clientFile", PerforceUtils.EscapePath(isProject ? ProjectFile : MarkerFile)), ("isMapped", ""), ("haveRev", "1"));
					default:
						throw new InvalidOperationException("Unexpected Perforce command: " + command);
				}
			}

			static byte[] Record(params (string Name, string? Value)[] fields)
			{
				return PerforceRecord.FromFields(new[] { new KeyValuePair<string, object>("code", "stat") }
					.Concat(fields.Where(field => field.Value != null).Select(field => new KeyValuePair<string, object>(field.Name, field.Value!))), false).Serialize();
			}

			sealed class DiscoveryConnection : IPerforceConnection
			{
				readonly DiscoveryServer _server;
				public IPerforceSettings Settings { get; }
				public ILogger Logger => NullLogger.Instance;
				public Tracer Tracer => PerforceConnection.DefaultTracer;

				public DiscoveryConnection(DiscoveryServer server, PerforceSettings settings)
				{
					_server = server;
					Settings = settings;
				}

				public IPerforceOutput Command(string command, IReadOnlyList<string> arguments, IReadOnlyList<string>? fileArguments, byte[]? inputData, string? promptResponse, bool interceptIo)
					=> new DiscoveryOutput(token => _server.ReadCommandAsync(Settings.ClientName, command, fileArguments, token));

				public PerforceRecord CreateRecord(List<KeyValuePair<string, object>> fields) => PerforceRecord.FromFields(fields, false);
				public void Dispose() => _server.DisposeClient(Settings.ClientName);
			}

			sealed class DiscoveryOutput : IPerforceOutput
			{
				readonly Func<CancellationToken, Task<byte[]>> _read;
				bool _readCompleted;
				public ReadOnlyMemory<byte> Data { get; private set; }

				public DiscoveryOutput(Func<CancellationToken, Task<byte[]>> read) => _read = read;
				public async Task<bool> ReadAsync(CancellationToken token)
				{
					if (_readCompleted)
					{
						return false;
					}
					Data = await _read(token);
					_readCompleted = true;
					return !Data.IsEmpty;
				}
				public void Discard(int numBytes) => Data = Data.Slice(numBytes);
				public ValueTask DisposeAsync() => ValueTask.CompletedTask;
			}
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
