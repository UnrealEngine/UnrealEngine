// Copyright Epic Games, Inc. All Rights Reserved.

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

	record class ProjectContextId
	{
		public required SourceWorkspaceId WorkspaceId { get; init; }
		public required string ProjectPath { get; init; }
	}

	record class SourceWorkspace
	{
		public required SourceWorkspaceId Id { get; init; }
		public required string RootDirectory { get; init; }
		public required string DisplayName { get; init; }
		public string? SourceControlLine { get; init; }
		public string? Revision { get; init; }

		// Provider-supplied variables for tool-defined command expansion. Not a wire contract.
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

		// Provider-supplied variables for tool-defined command expansion. Not a wire contract.
		public required IReadOnlyDictionary<string, string> Properties { get; init; }
	}

	record class ProjectContextSnapshot
	{
		public static ProjectContextSnapshot Empty { get; } = new ProjectContextSnapshot
		{
			Contexts = Array.Empty<ProjectContext>()
		};

		public required IReadOnlyList<ProjectContext> Contexts { get; init; }
	}
}
