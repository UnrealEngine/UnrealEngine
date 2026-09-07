// Copyright Epic Games, Inc. All Rights Reserved.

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

		public static ToolLaunchProfileSelection FromProfile(ToolLaunchProfile profile)
		{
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
				DeploymentId = profile.Id.DeploymentId.ToString(),
				ToolDefinedIndex = profile.Id.ToolDefinedIndex
			};
		}

		public ToolLaunchProfile? Resolve(IReadOnlyList<ToolLaunchProfile> profiles)
		{
			if (ProjectContextId != null)
			{
				if (CommandKey != null || DeploymentId != null || ToolDefinedIndex != null
					|| String.IsNullOrWhiteSpace(ProjectContextId.WorkspaceId?.ProviderId)
					|| String.IsNullOrWhiteSpace(ProjectContextId.WorkspaceId.WorkspaceKey)
					|| String.IsNullOrWhiteSpace(ProjectContextId.ProjectPath))
				{
					return null;
				}
				ToolLaunchProfile[] workspaceMatches = profiles.Where(profile =>
					profile.Id.ToolDefinedIndex == null && profile.Id.ProjectContextId == ProjectContextId).ToArray();
				return workspaceMatches.Length == 1 ? workspaceMatches[0] : null;
			}

			if (CommandKey is not { Length: 64 } || !CommandKey.All(Char.IsAsciiHexDigit)
				|| DeploymentId is not { Length: BinaryId.NumChars } || !BinaryId.TryParse(DeploymentId, out _) || ToolDefinedIndex is not >= 0)
			{
				return null;
			}
			ToolLaunchProfile[] commandMatches = profiles.Where(profile =>
				profile.Id.ProjectContextId == null
				&& profile.Id.ToolDefinedIndex is >= 0
				&& String.Equals(GetCommandKey(profile.Command), CommandKey, StringComparison.Ordinal)).ToArray();
			if (commandMatches.Length == 1)
			{
				return commandMatches[0];
			}

			// Identical commands are distinguishable by index only within the deployment that was selected.
			ToolLaunchProfile[] deploymentMatches = commandMatches.Where(profile =>
				String.Equals(profile.Id.DeploymentId.ToString(), DeploymentId, StringComparison.Ordinal)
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
	}
}
