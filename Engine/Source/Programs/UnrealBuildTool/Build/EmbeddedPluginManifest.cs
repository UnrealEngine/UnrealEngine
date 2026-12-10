// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Generates the source of the Projects module's embedded plugin manifest, which lets the plugin manager discover plugins compiled into an
/// executable that are missing from the staged .upluginmanifest. See TargetRules.EmbedPluginDescriptors.
/// </summary>
internal static class EmbeddedPluginManifest
{
	private const int BytesPerLine = 32;

	private static readonly JsonDocumentOptions s_documentOptions = new() { AllowTrailingCommas = true, CommentHandling = JsonCommentHandling.Skip };

	// Descriptor readers in UnrealBuildTool and at runtime match field names case-insensitively
	private static readonly JsonNodeOptions s_nodeOptions = new() { PropertyNameCaseInsensitive = true };

	/// <summary>
	/// Generates the Projects module source returning the descriptors of the given plugins and their dependencies as UTF-8 text, one line per
	/// plugin with tab-separated name, root directory, descriptor path and descriptor JSON. Throws if a given plugin cannot be embedded;
	/// dependencies that cannot be embedded are left to their staged descriptors. Game feature plugins cannot be embedded because the game feature
	/// subsystem only loads descriptors on disk, plugins in directories that staging relocates, and plugins with a platform
	/// extension because only the base descriptor is embedded.
	/// </summary>
	/// <param name="plugins">Plugins to embed</param>
	/// <param name="engineDirectory">The engine directory</param>
	/// <param name="projectDirectory">The project directory, or null for targets without a project</param>
	/// <param name="relocatedDirectories">Directories that staging relocates, such as additional plugin directories and remapped directories</param>
	/// <param name="childPluginSuffixes">Suffixes of the platform extension descriptors that apply to the target platform, such as its name and groups</param>
	/// <param name="disabledPluginModules">Modules disabled per plugin by the target rules</param>
	/// <returns>Lines of the generated source file</returns>
	internal static List<string> Generate(IEnumerable<UEBuildPlugin> plugins, DirectoryReference engineDirectory, DirectoryReference? projectDirectory, IEnumerable<DirectoryReference> relocatedDirectories, IReadOnlyList<string> childPluginSuffixes, IReadOnlyDictionary<string, IEnumerable<string>> disabledPluginModules)
	{
		// Matches the built-in game feature plugin folders of UGameFeaturesSubsystemSettings::IsValidGameFeaturePlugin
		List<DirectoryReference> gameFeatureDirectories = projectDirectory == null ? [] : Unreal.GetExtensionDirs(projectDirectory, Path.Combine("Plugins", "GameFeatures"), includePlatformDirectories: false);

		string? GetReasonNotEmbeddable(UEBuildPlugin plugin, out (string Root, string RelativeFileName) location)
		{
			location = default;
			if (gameFeatureDirectories.Any(x => plugin.File.IsUnderDirectory(x)))
			{
				return "it is a game feature plugin";
			}
			if (relocatedDirectories.Any(x => plugin.File.IsUnderDirectory(x)))
			{
				return "staging relocates its directory, as an additional plugin directory or a [Staging] RemapDirectories entry";
			}
			if (plugin.ChildFiles.Any(x => childPluginSuffixes.Any(suffix => x.GetFileNameWithoutExtension().Equals($"{plugin.Name}_{suffix}", StringComparison.OrdinalIgnoreCase))))
			{
				return "it has a platform extension for the target platform";
			}
			if (!TryGetRoot(plugin.File, engineDirectory, projectDirectory, out location))
			{
				return "it is not under the engine or project directory";
			}
			return null;
		}

		Dictionary<UEBuildPlugin, (string Root, string RelativeFileName)> embedded = [];
		foreach (UEBuildPlugin plugin in plugins)
		{
			string? reason = GetReasonNotEmbeddable(plugin, out (string Root, string RelativeFileName) location);
			if (reason != null)
			{
				throw new BuildException($"Plugin '{plugin.Name}' cannot have its descriptor embedded because {reason}.");
			}
			embedded[plugin] = location;
		}

		// Dependencies are needed to enable the plugins that depend on them, but are usually already staged
		foreach (UEBuildPlugin dependency in plugins.SelectMany(x => x.Dependencies ?? []).ToList())
		{
			if (!embedded.ContainsKey(dependency) && GetReasonNotEmbeddable(dependency, out (string Root, string RelativeFileName) location) == null)
			{
				embedded[dependency] = location;
			}
		}

		StringBuilder manifest = new();
		foreach ((UEBuildPlugin plugin, (string root, string relativeFileName)) in embedded.OrderBy(x => x.Key.Name, StringComparer.OrdinalIgnoreCase))
		{
			disabledPluginModules.TryGetValue(plugin.Name, out IEnumerable<string>? disabledModules);
			string[] fields = [plugin.Name, root, relativeFileName, ReadDescriptor(plugin.File, new HashSet<string>(disabledModules ?? [], StringComparer.OrdinalIgnoreCase))];
			if (fields.Any(x => x.Contains('\t', StringComparison.Ordinal) || x.Contains('\n', StringComparison.Ordinal) || x.Contains('\r', StringComparison.Ordinal)))
			{
				throw new BuildException($"Plugin '{plugin.Name}' cannot have its descriptor embedded because its name or descriptor path contains a tab or line break.");
			}
			manifest.Append(String.Join('\t', fields)).Append('\n');
		}

		List<string> lines =
		[
			"// Generated by UnrealBuildTool (EmbeddedPluginManifest.cs)",
			"#include \"EmbeddedPluginManifest.h\"",
			"",
			"namespace UE::Projects::Private",
			"{",
		];

		// Bytes rather than a string literal, which MSVC limits to 64KB and which would need escaping
		byte[] data = Encoding.UTF8.GetBytes(manifest.ToString());
		if (data.Length > 0)
		{
			lines.Add("\tstatic const uint8 GEmbeddedPluginManifest[] =");
			lines.Add("\t{");
			for (int offset = 0; offset < data.Length; offset += BytesPerLine)
			{
				StringBuilder line = new("\t\t");
				for (int index = offset; index < Math.Min(offset + BytesPerLine, data.Length); index++)
				{
					line.Append($"0x{data[index]:x2},");
				}
				lines.Add(line.ToString());
			}
			lines.Add("\t};");
			lines.Add("");
		}
		lines.Add("\tFUtf8StringView GetEmbeddedPluginManifest()");
		lines.Add("\t{");
		lines.Add(data.Length > 0 ? "\t\treturn FUtf8StringView(reinterpret_cast<const UTF8CHAR*>(GEmbeddedPluginManifest), sizeof(GEmbeddedPluginManifest));" : "\t\treturn {};");
		lines.Add("\t}");
		lines.Add("}");
		return lines;
	}

	/// <summary>
	/// Returns the root ("Engine" or "Project") a descriptor file is under and its path relative to that root
	/// </summary>
	private static bool TryGetRoot(FileReference file, DirectoryReference engineDirectory, DirectoryReference? projectDirectory, out (string Root, string RelativeFileName) location)
	{
		// A project nested under the engine directory is staged as a project
		if (projectDirectory != null && file.IsUnderDirectory(projectDirectory))
		{
			location = ("Project", file.MakeRelativeTo(projectDirectory).Replace('\\', '/'));
			return true;
		}
		if (file.IsUnderDirectory(engineDirectory))
		{
			location = ("Engine", file.MakeRelativeTo(engineDirectory).Replace('\\', '/'));
			return true;
		}
		location = default;
		return false;
	}

	/// <summary>
	/// Returns the compact JSON of a descriptor file without the given disabled modules. Embeds the file rather than the parsed descriptor so fields
	/// and platforms this build of UnrealBuildTool does not know are kept.
	/// </summary>
	private static string ReadDescriptor(FileReference file, HashSet<string> disabledModules)
	{
		JsonNode descriptor = JsonNode.Parse(FileReference.ReadAllText(file), s_nodeOptions, s_documentOptions) ?? throw new BuildException($"Plugin descriptor '{file}' is empty.");
		if (disabledModules.Count > 0 && descriptor["Modules"] is JsonArray modules)
		{
			modules.RemoveAll(x => x?["Name"] is JsonValue name && name.TryGetValue(out string? moduleName) && disabledModules.Contains(moduleName));
		}
		return descriptor.ToJsonString();
	}
}
