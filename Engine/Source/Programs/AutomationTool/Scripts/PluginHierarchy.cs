// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using UnrealBuildBase;
using UnrealBuildTool;

namespace AutomationScripts
{
#nullable enable
	/// <summary>
	/// Engine-level utility that scans all <c>.uplugin</c> files under the engine and project
	/// plugin directories and provides access to their <see cref="PluginDescriptor"/> objects
	/// and transitive dependency sets.
	/// <para>
	/// This is intentionally engine-generic — no game-specific logic lives here.
	/// </para>
	/// </summary>
	public sealed class PluginHierarchy
	{
		// Populated from UBT's discovery defaults in ReadFromProject.
		private readonly IReadOnlyDictionary<string, PluginDescriptor> _descriptors;
		private readonly IReadOnlyDictionary<string, FileReference>    _pluginFiles;

		private PluginHierarchy(
			IReadOnlyDictionary<string, PluginDescriptor> descriptors,
			IReadOnlyDictionary<string, FileReference>    pluginFiles)
		{
			_descriptors = descriptors;
			_pluginFiles  = pluginFiles;
		}

		// ---- Public API ----

		/// <summary>All known plugin names (from the scan).</summary>
		public IEnumerable<string> AllPluginNames => _descriptors.Keys;

		/// <summary>
		/// Returns the plugin-name → <see cref="PluginDescriptor"/> dictionary built during the scan.
		/// The dictionary is populated once (during <see cref="ReadFromProject"/>) and cached.
		/// </summary>
		public IReadOnlyDictionary<string, PluginDescriptor> GetPluginDescriptors() => _descriptors;

		/// <summary>
		/// Tries to return the source <c>.uplugin</c> <see cref="FileReference"/> for the given plugin,
		/// not its staged location. Staging may remap plugins from <c>AdditionalPluginDirectories</c>.
		/// Callers that need to read additional non-standard JSON fields (e.g. game-specific metadata)
		/// or inspect the on-disk location of a plugin can use this to open the file directly.
		/// </summary>
		public bool TryGetPluginFile(string pluginName, out FileReference? file) =>
			_pluginFiles.TryGetValue(pluginName, out file);

		// ---- Factory ----

		/// <summary>
		/// Discovers available plugins using UBT's cached descriptors and default override/version selection.
		/// This is not target-specific plugin resolution; <c>RequestedVersion</c> references are resolved by
		/// <c>UEBuildTarget.AddPlugin</c>. Malformed descriptors fail discovery, matching UBT.
		/// Callers modifying descriptors must invalidate UBT's cache before rediscovery.
		/// </summary>
		public static PluginHierarchy ReadFromProject(FileReference projectFile)
		{
			ProjectDescriptor project = ProjectDescriptor.FromFile(projectFile);
			Dictionary<string, PluginSet> plugins = Plugins.ToFilteredDictionary(
				Plugins.ReadAvailablePlugins(Unreal.EngineDirectory, projectFile.Directory, project.AdditionalPluginDirectories));
			var descriptors = new Dictionary<string, PluginDescriptor>(plugins.Count, StringComparer.OrdinalIgnoreCase);
			var pluginFiles = new Dictionary<string, FileReference>(plugins.Count, StringComparer.OrdinalIgnoreCase);
			foreach (PluginSet pluginSet in plugins.Values)
			{
				PluginInfo plugin = pluginSet.ChoiceVersion!;
				descriptors.Add(plugin.Name, plugin.Descriptor);
				pluginFiles.Add(plugin.Name, plugin.File);
			}

			Log.Logger.LogInformation("PluginHierarchy: scanned {Count} plugins.", descriptors.Count);

			return new PluginHierarchy(descriptors, pluginFiles);
		}

		/// <summary>
		/// Build a hierarchy directly from a plugin-name → <c>.uplugin</c>
		/// <see cref="FileReference"/> map, bypassing the on-disk scan in
		/// <see cref="ReadFromProject"/>. Only <see cref="AllPluginNames"/> and
		/// <see cref="TryGetPluginFile"/> are exercised by the mount-point allow-list
		/// gather (<c>IndividualAssetDownloadGather.GatherProjectMountPoints</c>), so the
		/// per-plugin <see cref="PluginDescriptor"/> values are not needed and are left
		/// absent.
		/// </summary>
		internal static PluginHierarchy CreateForTesting(IReadOnlyDictionary<string, FileReference> pluginFiles)
		{
			var descriptors = new Dictionary<string, PluginDescriptor>(StringComparer.OrdinalIgnoreCase);
			foreach (string name in pluginFiles.Keys)
			{
				// Value intentionally absent — never dereferenced on the mount-point path.
				descriptors[name] = null!;
			}
			return new PluginHierarchy(descriptors, pluginFiles);
		}

		/// <summary>
		/// Build a hierarchy from explicit <see cref="PluginDescriptor"/> values (carrying their
		/// <see cref="PluginDescriptor.Plugins"/> dependency lists) plus the matching <c>.uplugin</c>
		/// file map. Unlike the file-only overload, the descriptors are populated, so the transitive
		/// dependency walk (<c>GetPluginDependenciesRecursive</c>) and the GameFeatures path classification
		/// are both exercisable without any disk IO — used by the plugin→chunk map tests.
		/// </summary>
		internal static PluginHierarchy CreateForTesting(
			IReadOnlyDictionary<string, PluginDescriptor> descriptors,
			IReadOnlyDictionary<string, FileReference> pluginFiles)
		{
			return new PluginHierarchy(descriptors, pluginFiles);
		}

	}
#nullable disable
}
