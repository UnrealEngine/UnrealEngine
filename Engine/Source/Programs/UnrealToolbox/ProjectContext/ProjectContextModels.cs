// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	enum ProjectContextAvailability
	{
		Available,
		Unavailable,
		Ambiguous
	}

	record class SourceWorkspaceId
	{
		public required string ProviderId { get; init; }

		// Stable provider-owned value. Toolbox stores and compares it as a whole.
		public required string WorkspaceKey { get; init; }
	}

	sealed record class ProjectContextId
	{
		public required SourceWorkspaceId WorkspaceId { get; init; }

		string _projectPath = String.Empty;
		public required string ProjectPath
		{
			get => _projectPath;
			init => _projectPath = ProjectContextPath.NormalizeProjectPath(value);
		}

		public bool Equals(ProjectContextId? other)
		{
			return other != null
				&& WorkspaceId == other.WorkspaceId
				&& ProjectContextPath.Comparer.Equals(ProjectPath, other.ProjectPath);
		}

		public override int GetHashCode()
		{
			return HashCode.Combine(WorkspaceId, ProjectContextPath.Comparer.GetHashCode(ProjectPath));
		}
	}

	record class SourceWorkspace
	{
		public required SourceWorkspaceId Id { get; init; }
		public required string RootDirectory { get; init; }
		public required string DisplayName { get; init; }
		public string? SourceControlLine { get; init; }
		public string? Revision { get; init; }

		// Provider-supplied variables for tool-defined command expansion. Persisted in the versioned ProjectContexts.json cache format.
		public required IReadOnlyDictionary<string, string> Properties { get; init; }
	}

	record class ProjectContext
	{
		public required ProjectContextId Id { get; init; }
		public required SourceWorkspace Workspace { get; init; }
		public required string ProjectFile { get; init; }
		public string ProjectDirectory => Path.GetDirectoryName(ProjectFile) ?? String.Empty;
		public required ProjectContextAvailability Availability { get; init; }
		public string? UnavailableReason { get; init; }

		// Provider-supplied variables for tool-defined command expansion. Persisted in the versioned ProjectContexts.json cache format.
		public required IReadOnlyDictionary<string, string> Properties { get; init; }
	}

	record class ProjectContextSnapshot
	{
		public static ProjectContextSnapshot Empty { get; } = new ProjectContextSnapshot
		{
			Contexts = Array.Empty<ProjectContext>()
		};

		public required IReadOnlyList<ProjectContext> Contexts { get; init; }
		public bool IsComplete { get; init; } = true;
		public string? ConfigurationKey { get; init; }
		public IReadOnlyList<ProjectContextDiscoveryStatus> Statuses { get; init; } = Array.Empty<ProjectContextDiscoveryStatus>();
		public DateTimeOffset? LastAuthoritativeRefreshTime { get; init; }

		internal static ProjectContextSnapshot MergeIncomplete(ProjectContextSnapshot cachedSnapshot, ProjectContextSnapshot refreshedSnapshot)
		{
			if (!String.Equals(cachedSnapshot.ConfigurationKey, refreshedSnapshot.ConfigurationKey, StringComparison.Ordinal))
			{
				return refreshedSnapshot;
			}
			Dictionary<ProjectContextId, ProjectContext> refreshedContexts = new Dictionary<ProjectContextId, ProjectContext>();
			foreach (ProjectContext context in refreshedSnapshot.Contexts)
			{
				refreshedContexts[context.Id] = context;
			}

			List<ProjectContext> mergedContexts = new List<ProjectContext>(cachedSnapshot.Contexts.Count + refreshedSnapshot.Contexts.Count);
			HashSet<ProjectContextId> mergedContextIds = new HashSet<ProjectContextId>();
			foreach (ProjectContext cachedContext in cachedSnapshot.Contexts)
			{
				ProjectContext mergedContext = refreshedContexts.TryGetValue(cachedContext.Id, out ProjectContext? refreshedContext)
					? refreshedContext
					: cachedContext;
				if (mergedContextIds.Add(mergedContext.Id))
				{
					mergedContexts.Add(mergedContext);
				}
			}
			foreach (ProjectContext refreshedContext in refreshedSnapshot.Contexts)
			{
				if (mergedContextIds.Add(refreshedContext.Id))
				{
					mergedContexts.Add(refreshedContexts[refreshedContext.Id]);
				}
			}

			return new ProjectContextSnapshot
			{
				Contexts = mergedContexts,
				ConfigurationKey = refreshedSnapshot.ConfigurationKey,
				Statuses = refreshedSnapshot.Statuses,
				IsComplete = false,
				LastAuthoritativeRefreshTime = cachedSnapshot.LastAuthoritativeRefreshTime
			};
		}
	}
}
