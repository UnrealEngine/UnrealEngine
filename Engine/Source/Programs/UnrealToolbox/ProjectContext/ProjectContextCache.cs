// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using System.Security;

namespace UnrealToolbox
{
	class ProjectContextCache
	{
		public const int CurrentVersion = 1;
		internal static readonly TimeSpan MaxAge = TimeSpan.FromHours(24.0);

		readonly FileReference _file;

		public ProjectContextCache(FileReference file)
		{
			_file = file;
		}

		public bool TryLoad(out ProjectContextSnapshot snapshot, out string? failureReason)
		{
			return TryLoad(out snapshot, out _, out failureReason);
		}

		public virtual bool TryLoad(out ProjectContextSnapshot snapshot, out DateTimeOffset savedAt, out string? failureReason)
		{
			snapshot = ProjectContextSnapshot.Empty;
			savedAt = default;
			failureReason = null;
			try
			{
				bool fileExists = FileReference.Exists(_file);
				JsonConfig<ProjectContextCacheState> config = new JsonConfig<ProjectContextCacheState>(_file);
				if (!config.LoadSettings(throwOnError: true))
				{
					if (fileExists)
					{
						failureReason = "The cache file did not contain a valid project context cache.";
					}
					return false;
				}
				if (config.Current.Version != CurrentVersion)
				{
					failureReason = $"Unsupported cache version {config.Current.Version}.";
					return false;
				}
				savedAt = config.Current.SavedAt;

				if (config.Current.Contexts == null)
				{
					failureReason = "The cache contains an invalid project context.";
					return false;
				}

				List<ProjectContext> contexts = new List<ProjectContext>(config.Current.Contexts.Count);
				HashSet<ProjectContextId> contextIds = new HashSet<ProjectContextId>();
				foreach (ProjectContextCacheEntry? entry in config.Current.Contexts)
				{
					if (!TryCreateContext(entry, out ProjectContext context))
					{
						failureReason = "The cache contains an invalid project context.";
						return false;
					}
					if (!contextIds.Add(context.Id))
					{
						failureReason = "The cache contains duplicate project contexts.";
						return false;
					}
					contexts.Add(context);
				}

				snapshot = new ProjectContextSnapshot
				{
					Contexts = contexts,
					ConfigurationKey = config.Current.ConfigurationKey,
					IsComplete = config.Current.IsComplete ?? true,
					LastAuthoritativeRefreshTime = (config.Current.IsComplete ?? true) ? savedAt : null
				};
				return true;
			}
			catch (Exception ex)
			{
				failureReason = ex.Message;
				return false;
			}
		}

		internal static bool IsFresh(DateTimeOffset savedAt)
		{
			TimeSpan age = DateTimeOffset.UtcNow - savedAt;
			return age >= TimeSpan.Zero && age <= MaxAge;
		}

		public void Save(ProjectContextSnapshot snapshot, DateTimeOffset savedAt)
		{
			JsonConfig<ProjectContextCacheState> config = new JsonConfig<ProjectContextCacheState>(_file);
			ProjectContextCacheState state = new ProjectContextCacheState
			{
				Version = CurrentVersion,
				SavedAt = savedAt,
				ConfigurationKey = snapshot.ConfigurationKey,
				IsComplete = snapshot.IsComplete,
				Contexts = snapshot.Contexts.Select(context => (ProjectContextCacheEntry?)CreateEntry(context)).ToList()
			};
			config.UpdateSettings(state);
		}

		static ProjectContextCacheEntry CreateEntry(ProjectContext context)
		{
			return new ProjectContextCacheEntry
			{
				ProviderId = context.Id.WorkspaceId.ProviderId,
				WorkspaceKey = context.Id.WorkspaceId.WorkspaceKey,
				WorkspaceRootDirectory = context.Workspace.RootDirectory,
				WorkspaceDisplayName = context.Workspace.DisplayName,
				WorkspaceSourceControlLine = context.Workspace.SourceControlLine,
				WorkspaceRevision = context.Workspace.Revision,
				WorkspaceProperties = new Dictionary<string, string>(context.Workspace.Properties, StringComparer.Ordinal),
				ProjectPath = context.Id.ProjectPath,
				ProjectFile = context.ProjectFile,
				Availability = context.Availability,
				UnavailableReason = context.UnavailableReason,
				Properties = new Dictionary<string, string>(context.Properties, StringComparer.Ordinal)
			};
		}

		static bool TryCreateContext(ProjectContextCacheEntry? entry, out ProjectContext context)
		{
			context = null!;
			if (entry == null
				|| String.IsNullOrWhiteSpace(entry.ProviderId)
				|| !IsValidCacheString(entry.ProviderId)
				|| String.IsNullOrWhiteSpace(entry.WorkspaceKey)
				|| !IsValidCacheString(entry.WorkspaceKey)
				|| String.IsNullOrWhiteSpace(entry.WorkspaceRootDirectory)
				|| !IsValidCacheString(entry.WorkspaceRootDirectory)
				|| String.IsNullOrWhiteSpace(entry.WorkspaceDisplayName)
				|| !IsValidCacheString(entry.WorkspaceDisplayName)
				|| !IsValidOptionalCacheString(entry.WorkspaceSourceControlLine)
				|| !IsValidOptionalCacheString(entry.WorkspaceRevision)
				|| String.IsNullOrWhiteSpace(entry.ProjectPath)
				|| !IsValidCacheString(entry.ProjectPath)
				|| String.IsNullOrWhiteSpace(entry.ProjectFile)
				|| !IsValidCacheString(entry.ProjectFile)
				|| entry.WorkspaceProperties == null
				|| !AreValidProperties(entry.WorkspaceProperties)
				|| entry.Properties == null
				|| !AreValidProperties(entry.Properties)
				|| !Enum.IsDefined(entry.Availability)
				|| !IsValidOptionalCacheString(entry.UnavailableReason)
				|| !AreValidContextPaths(entry))
			{
				return false;
			}

			SourceWorkspaceId workspaceId = new SourceWorkspaceId
			{
				ProviderId = entry.ProviderId,
				WorkspaceKey = entry.WorkspaceKey
			};
			SourceWorkspace workspace = new SourceWorkspace
			{
				Id = workspaceId,
				RootDirectory = entry.WorkspaceRootDirectory,
				DisplayName = entry.WorkspaceDisplayName,
				SourceControlLine = entry.WorkspaceSourceControlLine,
				Revision = entry.WorkspaceRevision,
				Properties = new Dictionary<string, string>(entry.WorkspaceProperties, StringComparer.Ordinal)
			};
			context = new ProjectContext
			{
				Id = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = entry.ProjectPath },
				Workspace = workspace,
				ProjectFile = entry.ProjectFile,
				Availability = entry.Availability,
				UnavailableReason = entry.UnavailableReason,
				Properties = new Dictionary<string, string>(entry.Properties, StringComparer.Ordinal)
			};
			return true;
		}

		static bool AreValidProperties(Dictionary<string, string>? properties)
		{
			return properties != null
				&& properties.All(x => !String.IsNullOrWhiteSpace(x.Key) && IsValidCacheString(x.Key) && IsValidCacheString(x.Value));
		}

		static bool IsValidCacheString(string? value)
		{
			return value != null && value.IndexOf('\0', StringComparison.Ordinal) < 0;
		}

		static bool IsValidOptionalCacheString(string? value)
		{
			return value == null || IsValidCacheString(value);
		}

		static bool AreValidContextPaths(ProjectContextCacheEntry entry)
		{
			try
			{
				if (!TryGetFullPath(entry.WorkspaceRootDirectory, out string workspaceRoot)
					|| !TryGetFullPath(entry.ProjectFile, out string projectFile)
					|| !IsValidCacheString(entry.ProjectPath)
					|| Path.IsPathRooted(entry.ProjectPath)
					|| Path.IsPathFullyQualified(entry.ProjectPath)
					|| !ProjectContextPath.TryGetRelativePath(workspaceRoot, projectFile, out string relativeProjectPath)
					|| String.Equals(relativeProjectPath, ".", StringComparison.Ordinal))
				{
					return false;
				}

				return ProjectContextPath.Comparer.Equals(
					ProjectContextPath.NormalizeProjectPath(relativeProjectPath),
					ProjectContextPath.NormalizeProjectPath(entry.ProjectPath));
			}
			catch (Exception ex) when (ex is ArgumentException or NotSupportedException or IOException or SecurityException)
			{
				return false;
			}
		}

		static bool TryGetFullPath(string value, out string fullPath)
		{
			fullPath = String.Empty;
			if (!IsValidCacheString(value))
			{
				return false;
			}

			try
			{
				if (!Path.IsPathFullyQualified(value))
				{
					return false;
				}
				fullPath = Path.GetFullPath(value);
				return true;
			}
			catch (Exception ex) when (ex is ArgumentException or NotSupportedException or IOException or SecurityException)
			{
				return false;
			}
		}

		sealed class ProjectContextCacheState
		{
			public int Version { get; init; }
			public DateTimeOffset SavedAt { get; init; }
			public string? ConfigurationKey { get; init; }
			public bool? IsComplete { get; init; }
			public List<ProjectContextCacheEntry?>? Contexts { get; init; }
		}

		sealed class ProjectContextCacheEntry
		{
			public required string ProviderId { get; init; }
			public required string WorkspaceKey { get; init; }
			public required string WorkspaceRootDirectory { get; init; }
			public required string WorkspaceDisplayName { get; init; }
			public string? WorkspaceSourceControlLine { get; init; }
			public string? WorkspaceRevision { get; init; }
			public required Dictionary<string, string> WorkspaceProperties { get; init; }
			public required string ProjectPath { get; init; }
			public required string ProjectFile { get; init; }
			public required ProjectContextAvailability Availability { get; init; }
			public string? UnavailableReason { get; init; }
			public required Dictionary<string, string> Properties { get; init; }
		}
	}
}
