// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using System.Text.RegularExpressions;

namespace UnrealToolbox
{
	/// <summary>
	/// Generates launch profiles from WorkspaceTool templates and discovered project contexts.
	/// </summary>
	class WorkspaceProfileGenerator : IWorkspaceProfileGenerator
	{
		static readonly Regex s_propertyPattern = new Regex(@"\$\(([^)]+)\)", RegexOptions.CultureInvariant);

		/// <inheritdoc/>
		public IReadOnlyList<WorkspaceToolProfile> GenerateProfiles(
			ToolCommand template,
			IReadOnlyList<ProjectContext> contexts)
		{
			List<WorkspaceToolProfile> profiles = new List<WorkspaceToolProfile>();

			foreach (ProjectContext context in contexts)
			{
				if (context.Availability != ProjectContextAvailability.Available
					|| !HasRequiredProjectPaths(template, context))
				{
					continue;
				}

				CreatePropertyLookup(context, out Dictionary<string, string> properties, out HashSet<string> ambiguousProperties);

				if (TryExpandTemplate(template, properties, ambiguousProperties, out ToolCommand? command))
				{
					profiles.Add(new WorkspaceToolProfile
					{
						ContextId = context.Id,
						Command = command!
					});
				}
			}

			DeduplicateNames(profiles);
			return profiles;
		}

		static bool HasRequiredProjectPaths(ToolCommand template, ProjectContext context)
		{
			if (template.RequiredProjectPaths == null)
			{
				return true;
			}

			foreach (string requiredPath in template.RequiredProjectPaths)
			{
				try
				{
					if (!ToolCommand.IsValidRequiredProjectPath(requiredPath) || Path.IsPathRooted(requiredPath))
					{
						return false;
					}
					string platformPath = requiredPath.Replace('/', Path.DirectorySeparatorChar);
					string fullPath = Path.GetFullPath(Path.Combine(context.ProjectDirectory, platformPath));
					if (!ProjectContextPath.TryGetRelativePath(context.ProjectDirectory, fullPath, out _)
						|| !Path.Exists(fullPath))
					{
						return false;
					}
				}
				catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is IOException)
				{
					return false;
				}
			}
			return true;
		}

		internal static bool HasResolvableContextProperties(ToolCommand template, ProjectContext context)
			=> HasResolvableContextProperties(template, context, out _);

		internal static bool HasResolvableContextProperties(
			ToolCommand template,
			ProjectContext context,
			out bool requiresAuthoritativeRefresh)
		{
			requiresAuthoritativeRefresh = false;
			if (String.IsNullOrEmpty(template.FileName)
				|| s_propertyPattern.IsMatch(template.FileName))
			{
				return false;
			}

			CreatePropertyLookup(context, out Dictionary<string, string> properties, out HashSet<string> ambiguousProperties);
			if (!TryExpand(template.Name, properties, ambiguousProperties, out _)
				|| !TryExpand(template.WorkingDirectory, properties, ambiguousProperties, out _))
			{
				requiresAuthoritativeRefresh = true;
				return false;
			}

			if (template.Arguments != null)
			{
				foreach (string argument in template.Arguments)
				{
					if (argument == null)
					{
						return false;
					}
					if (!TryExpand(argument, properties, ambiguousProperties, out _))
					{
						requiresAuthoritativeRefresh = true;
						return false;
					}
				}
			}
			return true;
		}

		static void CreatePropertyLookup(
			ProjectContext context,
			out Dictionary<string, string> properties,
			out HashSet<string> ambiguousProperties)
		{
			properties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			ambiguousProperties = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach ((string key, string value) in context.Properties)
			{
				if (!properties.TryAdd(key, value))
				{
					ambiguousProperties.Add(key);
				}
			}
		}

		/// <summary>
		/// Expands a template ToolCommand with workspace properties.
		/// </summary>
		static bool TryExpandTemplate(
			ToolCommand template,
			Dictionary<string, string> properties,
			HashSet<string> ambiguousProperties,
			out ToolCommand? command)
		{
			command = null;
			if (String.IsNullOrEmpty(template.FileName)
				|| s_propertyPattern.IsMatch(template.FileName)
				|| !TryExpand(template.Name, properties, ambiguousProperties, out string? name)
				|| !TryExpand(template.WorkingDirectory, properties, ambiguousProperties, out string? workingDirectory))
			{
				return false;
			}

			List<string>? arguments = null;
			if (template.Arguments != null)
			{
				arguments = new List<string>(template.Arguments.Count);
				foreach (string argument in template.Arguments)
				{
					if (argument == null || !TryExpand(argument, properties, ambiguousProperties, out string? expandedArgument))
					{
						return false;
					}
					arguments.Add(expandedArgument!);
				}
			}

			command = new ToolCommand
			{
				Name = name,
				FileName = template.FileName,
				Arguments = arguments,
				WorkingDirectory = workingDirectory,
				LaunchHelper = template.LaunchHelper,
				WorkspaceTool = false
			};
			return true;
		}

		static bool TryExpand(
			string? value,
			Dictionary<string, string> properties,
			HashSet<string> ambiguousProperties,
			out string? expanded)
		{
			expanded = value;
			if (value == null)
			{
				return true;
			}

			foreach (Match match in s_propertyPattern.Matches(value))
			{
				string propertyName = match.Groups[1].Value;
				if (!properties.ContainsKey(propertyName) || ambiguousProperties.Contains(propertyName))
				{
					return false;
				}
			}

			expanded = StringUtils.ExpandProperties(value, properties);
			return !s_propertyPattern.IsMatch(expanded);
		}

		/// <summary>
		/// Deduplicates profile names by appending "(2)", "(3)", etc. when multiple profiles
		/// have the same name after property expansion.
		/// </summary>
		static void DeduplicateNames(List<WorkspaceToolProfile> profiles)
		{
			HashSet<string> usedNames = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

			foreach (WorkspaceToolProfile profile in profiles)
			{
				string baseName = profile.Command.Name ?? "Profile";
				string name = baseName;
				int suffix = 1;
				while (!usedNames.Add(name))
				{
					name = $"{baseName} ({++suffix})";
				}
				profile.Command.Name = name;
			}
		}
	}
}
