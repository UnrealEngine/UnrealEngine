// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Security;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	enum PerforceBranchMappingStatus
	{
		None,
		Mapped,
		Ambiguous
	}

	record class PerforceBranchMapping
	{
		public required PerforceBranchMappingStatus Status { get; init; }
		public string? MarkerFile { get; init; }
		public string? DepotFile { get; init; }
	}

	record class PerforceProjectRecord
	{
		public required string ProjectRelativePath { get; init; }
		public required string ProjectFile { get; init; }
		public required string DepotFile { get; init; }
	}

	class PerforceProjectContextSource : IPerforceProjectContextSource
	{
		internal const InfoOptions ClientInfoOptions = InfoOptions.None;
		internal const FStatOptions ProjectFStatOptions = FStatOptions.OnlyMapped | FStatOptions.OnlyHave;

		static readonly string[] s_projectPatterns = { "*.uproject", "*.uefnproject", "*/*.uproject", "*/*.uefnproject" };

		readonly ILogger<PerforceProjectContextSource> _logger;
		readonly Func<PerforceSettings, Task<IPerforceConnection>> _createConnection;

		public PerforceProjectContextSource(ILogger<PerforceProjectContextSource> logger)
			: this(logger, settings => PerforceConnection.CreateAsync(settings, logger))
		{
		}

		internal PerforceProjectContextSource(ILogger<PerforceProjectContextSource> logger, Func<PerforceSettings, Task<IPerforceConnection>> createConnection)
		{
			_logger = logger;
			_createConnection = createConnection;
		}

		public async Task<PerforceDiscoveryResult> DiscoverAsync(PerforceSettings settings, CancellationToken timeoutToken, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			using CancellationTokenSource discoveryCancellation = CancellationTokenSource.CreateLinkedTokenSource(timeoutToken, cancellationToken);
			CancellationToken discoveryToken = discoveryCancellation.Token;
			discoveryToken.ThrowIfCancellationRequested();
			using IPerforceConnection connection = await _createConnection(settings);
			InfoRecord info = await connection.GetInfoAsync(InfoOptions.ShortOutput, discoveryToken);
			string serverIdentity = GetServerIdentity(info);
			string currentUser = info.UserName ?? settings.UserName;
			List<ClientsRecord> clients = await connection.GetClientsAsync(ClientsOptions.None, currentUser, discoveryToken);
			ClientsRecord[] eligibleClients = clients.Where(client => IsClientEligible(client.Name, client.Owner, client.Host, currentUser, info.ClientHost, info.IsCaseSensitive)).ToArray();
			PerforceWorkspaceCandidate?[] workspaces = new PerforceWorkspaceCandidate?[eligibleClients.Length];
			PerforceWorkspaceIssue?[] issues = new PerforceWorkspaceIssue?[eligibleClients.Length];
			bool timedOut = false;
			try
			{
				await Parallel.ForEachAsync(Enumerable.Range(0, eligibleClients.Length), new ParallelOptions
				{
					// ponytail: four scans per connection, tune only after measuring server load and latency.
					MaxDegreeOfParallelism = 4,
					CancellationToken = discoveryToken
				}, async (index, token) =>
				{
					ClientsRecord client = eligibleClients[index];
					try
					{
						token.ThrowIfCancellationRequested();
						PerforceSettings clientSettings = new PerforceSettings(settings) { ClientName = client.Name };
						using IPerforceConnection clientConnection = await _createConnection(clientSettings);
						InfoRecord clientInfo = await clientConnection.GetInfoAsync(ClientInfoOptions, token);
						if (!TryGetClientRoot(clientInfo, Directory.Exists, out string? rootDirectory, out string? rootIssue, out bool rootIssueIsTransient))
						{
							issues[index] = new PerforceWorkspaceIssue
							{
								ClientName = client.Name,
								Message = rootIssue,
								IsTransient = rootIssueIsTransient
							};
							return;
						}

						IReadOnlyList<PerforceProjectCandidate> projects = await DiscoverProjectsAsync(
							clientConnection,
							client.Name,
							rootDirectory,
							info.IsCaseSensitive,
							token);
						if (projects.Count > 0)
						{
							workspaces[index] = CreateWorkspaceCandidate(client, rootDirectory, clientInfo.ClientStream, projects);
						}
					}
					catch (OperationCanceledException)
					{
						throw;
					}
					catch (Exception ex)
					{
						_logger.LogWarning(ex, "Unable to inspect Perforce client {ClientName}: {Message}", client.Name, ex.Message);
						issues[index] = new PerforceWorkspaceIssue
						{
							ClientName = client.Name,
							Message = ex.Message,
							IsTransient = IsTransientClientInspectionFailure(ex)
						};
					}
				});
			}
			catch (OperationCanceledException) when (timeoutToken.IsCancellationRequested && !cancellationToken.IsCancellationRequested)
			{
				timedOut = true;
			}
			cancellationToken.ThrowIfCancellationRequested();

			return new PerforceDiscoveryResult
			{
				ServerIdentity = serverIdentity,
				IsCaseSensitive = info.IsCaseSensitive,
				EligibleWorkspaceCount = eligibleClients.Length,
				TimedOut = timedOut,
				Workspaces = workspaces.OfType<PerforceWorkspaceCandidate>().ToArray(),
				Issues = issues.OfType<PerforceWorkspaceIssue>().ToArray()
			};
		}

		static async Task<IReadOnlyList<PerforceProjectCandidate>> DiscoverProjectsAsync(
			IPerforceConnection connection,
			string clientName,
			string rootDirectory,
			bool isCaseSensitive,
			CancellationToken cancellationToken)
		{
			List<HaveRecord> haveRecords = new List<HaveRecord>();
			List<FStatRecord> records = new List<FStatRecord>();
			string[] filters = s_projectPatterns.Select(pattern => $"//{clientName}/{pattern}").ToArray();
			await foreach (PerforceResponse<HaveRecord> response in connection.TryHaveAsync(filters, cancellationToken))
			{
				response.EnsureSuccess();
				haveRecords.Add(response.Data);
			}

			StringComparer serverComparer = isCaseSensitive ? StringComparer.Ordinal : StringComparer.OrdinalIgnoreCase;
			IReadOnlyList<string> depotFiles = SelectHaveDepotFiles(haveRecords, serverComparer);
			if (depotFiles.Count == 0)
			{
				return Array.Empty<PerforceProjectCandidate>();
			}

			await foreach (PerforceResponse<FStatRecord> response in connection.TryFStatAsync(ProjectFStatOptions, depotFiles.ToArray(), cancellationToken))
			{
				response.EnsureSuccess();
				records.Add(response.Data);
			}

			IReadOnlyList<PerforceProjectRecord> projects = SelectProjectRecords(rootDirectory, records, File.Exists);
			StringComparer localComparer = ProjectContextPath.Comparer;
			List<IReadOnlyList<string>> markerFilesByProject = new List<IReadOnlyList<string>>();
			List<string> markerFiles = new List<string>();
			foreach (PerforceProjectRecord project in projects)
			{
				List<string> projectMarkerFiles = new List<string>();
				DirectoryInfo? directory = new FileInfo(project.ProjectFile).Directory;
				while (directory != null && IsUnderOrEqual(rootDirectory, directory.FullName))
				{
					string marker = Path.Combine(directory.FullName, "Engine", "Build", "Build.version");
					if (File.Exists(marker))
					{
						projectMarkerFiles.Add(marker);
					}

					if (PathEquals(rootDirectory, directory.FullName))
					{
						break;
					}
					directory = directory.Parent;
				}
				markerFilesByProject.Add(projectMarkerFiles);
				markerFiles.AddRange(projectMarkerFiles);
			}

			List<FStatRecord> markerRecords = new List<FStatRecord>();
			IReadOnlyList<string> markerFileSpecs = CreateLocalFileSpecs(markerFiles, localComparer);
			if (markerFileSpecs.Count > 0)
			{
				await foreach (PerforceResponse<FStatRecord> response in connection.TryFStatAsync(FStatOptions.OnlyMapped, markerFileSpecs.ToArray(), cancellationToken))
				{
					response.EnsureSuccess();
					markerRecords.Add(response.Data);
				}
			}

			List<PerforceProjectCandidate> candidates = new List<PerforceProjectCandidate>();
			for (int index = 0; index < projects.Count; index++)
			{
				PerforceProjectRecord project = projects[index];
				PerforceBranchMapping mapping = ResolveBranchMapping(markerFilesByProject[index], markerRecords, localComparer, serverComparer);
				if (mapping.Status == PerforceBranchMappingStatus.Mapped)
				{
					DirectoryInfo branchDirectory = new FileInfo(mapping.MarkerFile!).Directory!.Parent!.Parent!;
					candidates.Add(CreateCandidate(project, branchDirectory.FullName, mapping.DepotFile, ProjectContextAvailability.Available, null));
				}
				else if (mapping.Status == PerforceBranchMappingStatus.Ambiguous)
				{
					candidates.Add(CreateCandidate(project, null, null, ProjectContextAvailability.Ambiguous, "The branch marker has multiple depot mappings."));
				}
				else
				{
					candidates.Add(CreateCandidate(project, null, null, ProjectContextAvailability.Unavailable, "No mapped Engine/Build/Build.version was found."));
				}
			}
			return candidates;
		}

		internal static PerforceWorkspaceCandidate CreateWorkspaceCandidate(
			ClientsRecord listedClient,
			string rootDirectory,
			string? currentStream,
			IReadOnlyList<PerforceProjectCandidate> projects)
		{
			return new PerforceWorkspaceCandidate
			{
				ClientName = listedClient.Name,
				RootDirectory = rootDirectory,
				Stream = currentStream,
				Projects = projects
			};
		}

		static PerforceProjectCandidate CreateCandidate(
			PerforceProjectRecord project,
			string? branchDirectory,
			string? branchDepotFile,
			ProjectContextAvailability availability,
			string? unavailableReason)
		{
			return new PerforceProjectCandidate
			{
				ProjectRelativePath = project.ProjectRelativePath,
				ProjectFile = project.ProjectFile,
				DepotFile = project.DepotFile,
				BranchDirectory = branchDirectory,
				BranchDepotFile = branchDepotFile,
				Availability = availability,
				UnavailableReason = unavailableReason
			};
		}

		internal static IReadOnlyList<PerforceProjectRecord> SelectProjectRecords(
			string workspaceRoot,
			IEnumerable<FStatRecord> records,
			Func<string, bool> fileExists)
		{
			List<PerforceProjectRecord> projects = new List<PerforceProjectRecord>();
			foreach (FStatRecord record in records)
			{
				if (record.HeadAction == FileAction.Delete
					|| record.HeadAction == FileAction.MoveDelete
					|| String.IsNullOrWhiteSpace(record.ClientFile)
					|| String.IsNullOrWhiteSpace(record.DepotFile))
				{
					continue;
				}

				string projectFile = Path.GetFullPath(PerforceUtils.UnescapePath(record.ClientFile));
				if (!fileExists(projectFile))
				{
					continue;
				}
				projectFile = ProjectContextPath.NormalizeExistingFile(projectFile);
				if (!TryGetRelativeProjectPath(workspaceRoot, projectFile, out string? relativePath)
					|| relativePath.Count(x => x == '/') > 1)
				{
					continue;
				}

				projects.Add(new PerforceProjectRecord
				{
					ProjectRelativePath = relativePath,
					ProjectFile = projectFile,
					DepotFile = record.DepotFile
				});
			}
			return projects;
		}

		internal static IReadOnlyList<string> SelectHaveDepotFiles(IEnumerable<HaveRecord> records, StringComparer serverComparer)
		{
			return records
				.Where(x => !String.IsNullOrWhiteSpace(x.DepotFile))
				.Select(x => x.DepotFile)
				.Distinct(serverComparer)
				.ToList();
		}

		internal static IReadOnlyList<string> CreateLocalFileSpecs(IEnumerable<string> localFiles, StringComparer localComparer)
		{
			return localFiles
				.Distinct(localComparer)
				.Select(PerforceUtils.EscapePath)
				.ToList();
		}

		internal static PerforceBranchMapping ResolveBranchMapping(IEnumerable<FStatRecord> records, StringComparer serverComparer)
		{
			List<string> depotFiles = records
				.Where(x => x.IsMapped && !String.IsNullOrWhiteSpace(x.DepotFile))
				.Select(x => x.DepotFile!)
				.Distinct(serverComparer)
				.ToList();
			if (depotFiles.Count == 0)
			{
				return new PerforceBranchMapping { Status = PerforceBranchMappingStatus.None };
			}
			if (depotFiles.Count == 1)
			{
				return new PerforceBranchMapping { Status = PerforceBranchMappingStatus.Mapped, DepotFile = depotFiles[0] };
			}
			return new PerforceBranchMapping { Status = PerforceBranchMappingStatus.Ambiguous };
		}

		internal static PerforceBranchMapping ResolveBranchMapping(
			IEnumerable<string> markerFiles,
			IEnumerable<FStatRecord> records,
			StringComparer localComparer,
			StringComparer serverComparer)
		{
			foreach (string markerFile in markerFiles)
			{
				PerforceBranchMapping mapping = ResolveBranchMapping(
					records.Where(x => !String.IsNullOrWhiteSpace(x.ClientFile)
						&& localComparer.Equals(PerforceUtils.UnescapePath(x.ClientFile), markerFile)),
					serverComparer);
				if (mapping.Status != PerforceBranchMappingStatus.None)
				{
					return mapping with { MarkerFile = markerFile };
				}
			}
			return new PerforceBranchMapping { Status = PerforceBranchMappingStatus.None };
		}

		internal static bool IsClientEligible(
			string? clientName,
			string? owner,
			string? host,
			string currentUser,
			string? currentHost,
			bool isCaseSensitive)
		{
			StringComparison userComparison = isCaseSensitive ? StringComparison.Ordinal : StringComparison.OrdinalIgnoreCase;
			return !String.IsNullOrWhiteSpace(clientName)
				&& !String.IsNullOrWhiteSpace(owner)
				&& String.Equals(owner, currentUser, userComparison)
				&& (String.IsNullOrWhiteSpace(host)
					|| (!String.IsNullOrWhiteSpace(currentHost) && String.Equals(host, currentHost, StringComparison.OrdinalIgnoreCase)));
		}

		internal static bool TryGetClientRoot(
			InfoRecord info,
			Func<string, bool> directoryExists,
			[NotNullWhen(true)] out string? rootDirectory,
			[NotNullWhen(false)] out string? issue,
			out bool issueIsTransient)
		{
			if (String.IsNullOrWhiteSpace(info.ClientRoot))
			{
				rootDirectory = null;
				issue = "The client does not define a local root.";
				issueIsTransient = false;
				return false;
			}

			string fullRootDirectory;
			try
			{
				fullRootDirectory = Path.GetFullPath(info.ClientRoot);
			}
			catch (Exception ex) when (ex is ArgumentException or NotSupportedException or IOException or SecurityException)
			{
				rootDirectory = null;
				issue = "The client root is invalid.";
				issueIsTransient = false;
				return false;
			}

			if (!directoryExists(fullRootDirectory))
			{
				rootDirectory = null;
				issue = "The client root does not exist locally.";
				issueIsTransient = false;
				return false;
			}
			rootDirectory = fullRootDirectory;
			rootDirectory = ProjectContextPath.NormalizeExistingDirectory(rootDirectory);

			issue = null;
			issueIsTransient = false;
			return true;
		}

		internal static bool IsTransientClientInspectionFailure(Exception exception)
		{
			return exception is not PerforceException { Error: { Generic: PerforceGenericCode.Client } };
		}

		internal static bool TryGetRelativeProjectPath(string workspaceRoot, string projectFile, [NotNullWhen(true)] out string? relativePath)
		{
			if (!ProjectContextPath.TryGetRelativePath(workspaceRoot, projectFile, out string candidate))
			{
				relativePath = null;
				return false;
			}
			relativePath = candidate.Replace(Path.DirectorySeparatorChar, '/').Replace(Path.AltDirectorySeparatorChar, '/');
			return true;
		}

		static string GetServerIdentity(InfoRecord info)
		{
			if (!String.IsNullOrWhiteSpace(info.ServerId))
			{
				return info.ServerId.Trim();
			}
			if (!String.IsNullOrWhiteSpace(info.ServerAddress))
			{
				return info.ServerAddress.Trim();
			}
			throw new InvalidOperationException("Perforce did not report a server identity.");
		}

		static bool IsUnderOrEqual(string rootDirectory, string candidateDirectory)
		{
			return ProjectContextPath.TryGetRelativePath(rootDirectory, candidateDirectory, out _);
		}

		static bool PathEquals(string left, string right)
		{
			string normalizedLeft = Path.TrimEndingDirectorySeparator(Path.GetFullPath(left));
			string normalizedRight = Path.TrimEndingDirectorySeparator(Path.GetFullPath(right));
			return ProjectContextPath.Comparer.Equals(normalizedLeft, normalizedRight);
		}
	}
}
