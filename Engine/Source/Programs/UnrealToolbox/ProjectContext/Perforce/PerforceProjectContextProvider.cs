// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	class PerforceProjectContextProvider : IProjectContextProvider
	{
		internal const string ProviderName = "perforce";

		readonly IPerforceProjectContextSource _source;
		readonly ILogger<PerforceProjectContextProvider> _logger;

		public string ProviderId => ProviderName;

		public PerforceProjectContextProvider(IPerforceProjectContextSource source, ILogger<PerforceProjectContextProvider> logger)
		{
			_source = source;
			_logger = logger;
		}

		public async Task<ProjectContextDiscoveryResult> DiscoverAsync(CancellationToken cancellationToken)
		{
			PerforceDiscoveryResult discovery = await _source.DiscoverAsync(cancellationToken);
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
						contexts.Add(CreateContext(contextId, workspace, candidate, project, ProjectContextAvailability.Ambiguous, reason));
						_logger.LogWarning("{Message}", reason);
						continue;
					}

					contexts.Add(CreateContext(contextId, workspace, candidate, project, project.Availability, project.UnavailableReason));
					if (project.Availability == ProjectContextAvailability.Ambiguous)
					{
						string reason = project.UnavailableReason ?? $"Project '{projectGroup.Key}' is ambiguous.";
						_logger.LogWarning("{Message}", reason);
					}
				}
			}

			return new ProjectContextDiscoveryResult(contexts, discovery.Issues.All(issue => !issue.IsTransient));
		}

		static ProjectContext CreateContext(
			ProjectContextId contextId,
			SourceWorkspace workspace,
			PerforceWorkspaceCandidate workspaceCandidate,
			PerforceProjectCandidate project,
			ProjectContextAvailability availability,
			string? unavailableReason)
		{
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
			{
				["WorkspaceRoot"] = workspace.RootDirectory,
				["DisplayName"] = workspace.DisplayName,
				["ProjectFile"] = project.ProjectFile,
				["ProjectDir"] = Path.GetDirectoryName(project.ProjectFile) ?? String.Empty,
				["SourceControlProvider"] = ProviderName,
				["P4CLIENT"] = workspaceCandidate.ClientName,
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
