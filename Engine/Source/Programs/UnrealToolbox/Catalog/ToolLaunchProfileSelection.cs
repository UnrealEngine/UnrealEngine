// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Security.Cryptography;
using System.Text.Json;
using EpicGames.Horde;

namespace UnrealToolbox
{
	sealed record class ToolLaunchProfileSelection
	{
		public ProjectContextId? ProjectContextId { get; init; }
		public string? CommandKey { get; init; }
		public string? DeploymentId { get; init; }
		public int? ToolDefinedIndex { get; init; }
		public ExternalToolProfileIdentity? ExternalIdentity { get; init; }

		public static ToolLaunchProfileSelection FromProfile(ToolLaunchProfile profile)
		{
			if (profile.Id.ExternalIdentity != null && profile.Id.DeploymentId == null)
			{
				return new ToolLaunchProfileSelection
				{
					ExternalIdentity = profile.Id.ExternalIdentity,
					CommandKey = GetCommandKey(profile.Command),
					ProjectContextId = profile.Id.ProjectContextId,
					ToolDefinedIndex = profile.Id.ToolDefinedIndex,
				};
			}
			if (profile.Id.ProjectContextId != null && profile.Id.ToolDefinedIndex == null)
			{
				return new ToolLaunchProfileSelection { ProjectContextId = profile.Id.ProjectContextId };
			}
			if (profile.Id.ProjectContextId != null || profile.Id.ToolDefinedIndex is not >= 0)
			{
				throw new ArgumentException("The launch profile must identify either a workspace context or a tool-defined command.", nameof(profile));
			}
			return new ToolLaunchProfileSelection
			{
				CommandKey = GetCommandKey(profile.Command),
				DeploymentId = profile.Id.DeploymentId?.ToString(),
				ToolDefinedIndex = profile.Id.ToolDefinedIndex
			};
		}

		public ToolLaunchProfile? Resolve(IReadOnlyList<ToolLaunchProfile> profiles)
		{
			if (ExternalIdentity != null)
			{
				if (DeploymentId != null || CommandKey is not { Length: 64 } || !CommandKey.All(Char.IsAsciiHexDigit)
					|| ExternalIdentity.Source == null || !Enum.IsDefined(ExternalIdentity.Source.Kind)
					|| String.IsNullOrWhiteSpace(ExternalIdentity.ToolId.ToString()) || String.IsNullOrWhiteSpace(ExternalIdentity.Revision)
					|| ExternalIdentity.SnapshotKey is not { Length: 64 } || !ExternalIdentity.SnapshotKey.All(Char.IsAsciiHexDigit)
					|| (ProjectContextId != null && !IsValidContextId(ProjectContextId))
					|| (ProjectContextId == null ? ToolDefinedIndex is not >= 0 : ToolDefinedIndex != null))
				{
					return null;
				}
				ToolLaunchProfile[] externalMatches = profiles.Where(profile => profile.Id.DeploymentId == null
					&& profile.Id.ExternalIdentity?.ToolId == ExternalIdentity.ToolId
					&& Equals(profile.Id.ExternalIdentity?.Source, ExternalIdentity.Source)
					&& profile.Id.ProjectContextId == ProjectContextId
					&& String.Equals(GetCommandKey(profile.Command), CommandKey, StringComparison.Ordinal)).ToArray();
				if (externalMatches.Length == 1)
				{
					return externalMatches[0];
				}
				ToolLaunchProfile[] snapshotMatches = externalMatches.Where(profile => profile.Id.ExternalIdentity == ExternalIdentity
					&& profile.Id.ToolDefinedIndex == ToolDefinedIndex).ToArray();
				return snapshotMatches.Length == 1 ? snapshotMatches[0] : null;
			}
			if (ProjectContextId != null)
			{
				if (CommandKey != null || DeploymentId != null || ToolDefinedIndex != null
					|| !IsValidContextId(ProjectContextId))
				{
					return null;
				}
				ToolLaunchProfile[] workspaceMatches = profiles.Where(profile =>
					profile.Id.ExternalIdentity == null && profile.Id.ToolDefinedIndex == null && profile.Id.ProjectContextId == ProjectContextId).ToArray();
				return workspaceMatches.Length == 1 ? workspaceMatches[0] : null;
			}

			if (CommandKey is not { Length: 64 } || !CommandKey.All(Char.IsAsciiHexDigit)
				|| DeploymentId is not { Length: BinaryId.NumChars } || !BinaryId.TryParse(DeploymentId, out _) || ToolDefinedIndex is not >= 0)
			{
				return null;
			}
			ToolLaunchProfile[] commandMatches = profiles.Where(profile =>
				profile.Id.ExternalIdentity == null && profile.Id.ProjectContextId == null
				&& profile.Id.ToolDefinedIndex is >= 0
				&& String.Equals(GetCommandKey(profile.Command), CommandKey, StringComparison.Ordinal)).ToArray();
			if (commandMatches.Length == 1)
			{
				return commandMatches[0];
			}

			// Identical commands are distinguishable by index only within the deployment that was selected.
			ToolLaunchProfile[] deploymentMatches = commandMatches.Where(profile =>
				String.Equals(profile.Id.DeploymentId?.ToString(), DeploymentId, StringComparison.Ordinal)
				&& profile.Id.ToolDefinedIndex == ToolDefinedIndex).ToArray();
			return deploymentMatches.Length == 1 ? deploymentMatches[0] : null;
		}

		internal static string GetCommandKey(ToolCommand command)
		{
			// Hash declared values only. Profile display names and resolved deployment paths can change on update.
			object?[] declaredValues = new object?[]
			{
				command.Name,
				command.FileName,
				command.Arguments,
				command.WorkingDirectory
			};
			// Preserve the legacy four-value hash exactly when no helper was declared.
			byte[] data = JsonSerializer.SerializeToUtf8Bytes(command.LaunchHelper == null
				? declaredValues
				: declaredValues.Append(command.LaunchHelper).ToArray());
			return Convert.ToHexString(SHA256.HashData(data));
		}

		static bool IsValidContextId(ProjectContextId id)
			=> !String.IsNullOrWhiteSpace(id.WorkspaceId?.ProviderId) && !String.IsNullOrWhiteSpace(id.WorkspaceId.WorkspaceKey)
				&& !String.IsNullOrWhiteSpace(id.ProjectPath);
	}
}
