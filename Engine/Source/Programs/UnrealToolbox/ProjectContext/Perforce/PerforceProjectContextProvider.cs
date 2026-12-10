// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Text.Json;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	class PerforceProjectContextProvider : IProjectContextProvider
	{
		internal const string ProviderName = "perforce";
		const int FileNotFoundErrorCode = 2;

		readonly IPerforceProjectContextSource _source;
		readonly ILogger<PerforceProjectContextProvider> _logger;
		readonly JsonConfig<PerforceConnectionSettings>? _connectionConfig;
		readonly PerforceSettings _defaults;

		public string ProviderId => ProviderName;
		public string ConfigurationKey => JsonSerializer.Serialize(GetConnections());

		public PerforceProjectContextProvider(IPerforceProjectContextSource source, ILogger<PerforceProjectContextProvider> logger, JsonConfig<PerforceConnectionSettings>? connectionConfig = null, PerforceSettings? defaults = null)
		{
			_source = source;
			_logger = logger;
			_connectionConfig = connectionConfig;
			_defaults = defaults ?? new PerforceSettings(PerforceEnvironment.Default);
		}

		IReadOnlyList<PerforceConnectionEntry> GetConnections()
			=> (_connectionConfig?.Current ?? new PerforceConnectionSettings()).GetConnections(_defaults);

		public async Task<ProjectContextDiscoveryResult> DiscoverAsync(CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			ProjectContextDiscoveryResult[] results = await Task.WhenAll(GetConnections().Select(connection => DiscoverConnectionAsync(connection, cancellationToken)));
			return new ProjectContextDiscoveryResult(results.SelectMany(result => result.Contexts).DistinctBy(context => context.Id).ToArray(), results.All(result => result.IsComplete))
			{
				Statuses = results.SelectMany(result => result.Statuses).ToArray(),
				TimedOut = results.Any(result => result.TimedOut)
			};
		}

		async Task<ProjectContextDiscoveryResult> DiscoverConnectionAsync(PerforceConnectionEntry entry, CancellationToken cancellationToken)
		{
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
			try
			{
				string? validationError = entry.Validate();
				if (validationError != null)
				{
					return ConnectionFailure(entry, validationError);
				}
				PerforceSettings settings = new PerforceSettings(_defaults)
				{
					ServerAndPort = entry.ServerAndPort,
					UserName = entry.UserName,
					ClientName = null,
					Password = String.Equals(entry.ServerAndPort, _defaults.ServerAndPort, StringComparison.OrdinalIgnoreCase)
						&& String.Equals(entry.UserName, _defaults.UserName, StringComparison.Ordinal) ? _defaults.Password : null
				};
				_logger.LogInformation("Discovering Perforce workspaces on {Server} for {User}", entry.ServerAndPort, entry.UserName);
				PerforceDiscoveryResult discovery = await _source.DiscoverAsync(settings, timeout.Token, cancellationToken);
				cancellationToken.ThrowIfCancellationRequested();
				ProjectContextDiscoveryResult result = CreateContexts(discovery, entry);
				int workspaceCount = Math.Max(discovery.EligibleWorkspaceCount, discovery.Workspaces.Count);
				int availableCount = result.Contexts.Count(context => context.Availability == ProjectContextAvailability.Available);
				string message = workspaceCount == 0
					? "No workspaces found for this user and computer."
					: result.Contexts.Count == 0
						? $"{workspaceCount} workspaces found, but no synced Unreal projects were found."
						: $"{workspaceCount} workspaces, {result.Contexts.Count} projects, {availableCount} available.";
				if (discovery.Issues.Count > 0)
				{
					message += $" {discovery.Issues.Count} workspaces could not be inspected. See the log for details.";
				}
				if (discovery.TimedOut)
				{
					message += " Discovery timed out. Completed workspaces have been retained. Refresh to try again.";
				}
				_logger.LogInformation("Perforce discovery on {Server}: {Result}", entry.ServerAndPort, message);
				return result with { Statuses = new[] { new ProjectContextDiscoveryStatus(entry.DisplayName, message, result.IsComplete) } };
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (OperationCanceledException)
			{
				_logger.LogWarning("Perforce discovery timed out on {Server}", entry.ServerAndPort);
				return ConnectionFailure(entry, "Discovery timed out. Check the connection and refresh workspaces.") with { TimedOut = true };
			}
			// EpicGames.Perforce runs p4 as a child process. Windows and POSIX both report a missing executable as code 2.
			catch (Win32Exception ex) when (ex.NativeErrorCode == FileNotFoundErrorCode)
			{
				_logger.LogWarning(ex, "Perforce command-line client not found while discovering {Server}", entry.ServerAndPort);
				// Apps started from Finder do not get the shell PATH. Name the writable folders that PerforceChildProcess.GetExecutable checks first.
				string message = OperatingSystem.IsMacOS()
					? "Perforce command-line client (p4) not found. Install it in /opt/homebrew/bin or /usr/local/bin, then refresh workspaces."
					: "Perforce command-line client (p4) not found. Install it or add it to PATH, then restart Unreal Toolbox.";
				return ConnectionFailure(entry, message);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Perforce discovery failed on {Server}", entry.ServerAndPort);
				return ConnectionFailure(entry, "Connection or discovery failed. Check the server, user and Perforce sign-in. See the log for details.");
			}
		}

		static ProjectContextDiscoveryResult ConnectionFailure(PerforceConnectionEntry entry, string message)
			=> new ProjectContextDiscoveryResult(Array.Empty<ProjectContext>(), false)
			{
				Statuses = new[] { new ProjectContextDiscoveryStatus(entry.DisplayName, message, false) }
			};

		ProjectContextDiscoveryResult CreateContexts(PerforceDiscoveryResult discovery, PerforceConnectionEntry entry)
		{
			List<ProjectContext> contexts = new List<ProjectContext>();
			foreach (PerforceWorkspaceIssue issue in discovery.Issues)
			{
				_logger.LogWarning("Perforce client {ClientName} could not be inspected: {Message}", issue.ClientName, issue.Message);
			}
			StringComparer localPathComparer = ProjectContextPath.Comparer;
			StringComparer serverComparer = discovery.IsCaseSensitive ? StringComparer.Ordinal : StringComparer.OrdinalIgnoreCase;

			foreach (PerforceWorkspaceCandidate candidate in discovery.Workspaces)
			{
				SourceWorkspaceId workspaceId = new SourceWorkspaceId
				{
					ProviderId = ProviderName,
					WorkspaceKey = CreateWorkspaceKey(discovery.ServerIdentity, candidate.ClientName, discovery.IsCaseSensitive)
				};
				SourceWorkspace workspace = new SourceWorkspace
				{
					Id = workspaceId,
					RootDirectory = candidate.RootDirectory,
					DisplayName = candidate.ClientName,
					SourceControlLine = candidate.Stream,
					Properties = CreateWorkspaceProperties(candidate)
				};

				IEnumerable<IGrouping<string, PerforceProjectCandidate>> projectGroups = candidate.Projects.GroupBy(
					x => NormalizeProjectPath(x.ProjectRelativePath),
					localPathComparer);
				foreach (IGrouping<string, PerforceProjectCandidate> projectGroup in projectGroups)
				{
					List<PerforceProjectCandidate> distinct = DistinctCandidates(projectGroup, localPathComparer, serverComparer);
					PerforceProjectCandidate project = distinct[0];
					ProjectContextId contextId = new ProjectContextId
					{
						WorkspaceId = workspaceId,
						ProjectPath = projectGroup.Key
					};

					if (distinct.Count > 1)
					{
						string reason = $"Project '{projectGroup.Key}' has multiple depot mappings in client '{candidate.ClientName}'.";
						contexts.Add(CreateContext(contextId, workspace, candidate, project, ProjectContextAvailability.Ambiguous, reason, entry));
						_logger.LogWarning("{Message}", reason);
						continue;
					}

					contexts.Add(CreateContext(contextId, workspace, candidate, project, project.Availability, project.UnavailableReason, entry));
					if (project.Availability == ProjectContextAvailability.Ambiguous)
					{
						string reason = project.UnavailableReason ?? $"Project '{projectGroup.Key}' is ambiguous.";
						_logger.LogWarning("{Message}", reason);
					}
				}
			}

			return new ProjectContextDiscoveryResult(contexts, !discovery.TimedOut && discovery.Issues.All(issue => !issue.IsTransient)) { TimedOut = discovery.TimedOut };
		}

		static ProjectContext CreateContext(
			ProjectContextId contextId,
			SourceWorkspace workspace,
			PerforceWorkspaceCandidate workspaceCandidate,
			PerforceProjectCandidate project,
			ProjectContextAvailability availability,
			string? unavailableReason,
			PerforceConnectionEntry entry)
		{
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
			{
				["WorkspaceRoot"] = workspace.RootDirectory,
				["DisplayName"] = workspace.DisplayName,
				["ProjectFile"] = project.ProjectFile,
				["ProjectDir"] = Path.GetDirectoryName(project.ProjectFile) ?? String.Empty,
				["SourceControlProvider"] = ProviderName,
				["P4CLIENT"] = workspaceCandidate.ClientName,
				["P4PORT"] = entry.ServerAndPort,
				["P4USER"] = entry.UserName,
				["Perforce.Client"] = workspaceCandidate.ClientName
			};
			if (!String.IsNullOrWhiteSpace(workspaceCandidate.Stream))
			{
				properties["SourceControlLine"] = workspaceCandidate.Stream;
				properties["Stream"] = workspaceCandidate.Stream;
				properties["Perforce.Stream"] = workspaceCandidate.Stream;
			}
			if (availability == ProjectContextAvailability.Available && project.BranchDirectory != null)
			{
				properties["BranchDir"] = project.BranchDirectory;
			}

			return new ProjectContext
			{
				Id = contextId,
				Workspace = workspace,
				ProjectFile = project.ProjectFile,
				Availability = availability,
				UnavailableReason = unavailableReason,
				Properties = properties
			};
		}

		static IReadOnlyDictionary<string, string> CreateWorkspaceProperties(PerforceWorkspaceCandidate candidate)
		{
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
			{
				["P4CLIENT"] = candidate.ClientName,
				["Perforce.Client"] = candidate.ClientName
			};
			if (!String.IsNullOrWhiteSpace(candidate.Stream))
			{
				properties["SourceControlLine"] = candidate.Stream;
				properties["Stream"] = candidate.Stream;
				properties["Perforce.Stream"] = candidate.Stream;
			}
			return properties;
		}

		static List<PerforceProjectCandidate> DistinctCandidates(
			IEnumerable<PerforceProjectCandidate> candidates,
			StringComparer localPathComparer,
			StringComparer serverComparer)
		{
			List<PerforceProjectCandidate> distinct = new List<PerforceProjectCandidate>();
			foreach (PerforceProjectCandidate candidate in candidates)
			{
				if (!distinct.Any(x => CandidatesEqual(x, candidate, localPathComparer, serverComparer)))
				{
					distinct.Add(candidate);
				}
			}
			return distinct;
		}

		static bool CandidatesEqual(
			PerforceProjectCandidate left,
			PerforceProjectCandidate right,
			StringComparer localPathComparer,
			StringComparer serverComparer)
		{
			return localPathComparer.Equals(left.ProjectFile, right.ProjectFile)
				&& serverComparer.Equals(left.DepotFile, right.DepotFile)
				&& localPathComparer.Equals(left.BranchDirectory ?? String.Empty, right.BranchDirectory ?? String.Empty)
				&& serverComparer.Equals(left.BranchDepotFile ?? String.Empty, right.BranchDepotFile ?? String.Empty)
				&& left.Availability == right.Availability
				&& String.Equals(left.UnavailableReason, right.UnavailableReason, StringComparison.Ordinal);
		}

		static string NormalizeProjectPath(string projectPath)
		{
			return projectPath.Replace('\\', '/').TrimStart('/');
		}

		internal static string CreateWorkspaceKey(string serverIdentity, string clientName, bool isCaseSensitive)
		{
			string normalizedClient = isCaseSensitive ? clientName.Trim() : clientName.Trim().ToUpperInvariant();
			return $"{serverIdentity.Trim()}|{normalizedClient}";
		}
	}
}
