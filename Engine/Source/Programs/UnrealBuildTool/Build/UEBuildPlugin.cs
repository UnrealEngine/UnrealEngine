// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Stores information about a plugin that is being built for a target
	/// </summary>
	class UEBuildPlugin
	{
		/// <summary>
		/// Information about the plugin
		/// </summary>
		public PluginInfo Info;

		/// <summary>
		/// Modules that this plugin belongs to
		/// </summary>
		public List<UEBuildModuleCPP> Modules = [];

		/// <summary>
		/// Recursive
		/// </summary>
		public HashSet<UEBuildPlugin>? Dependencies;

		/// <summary>
		/// Whether the descriptor for this plugin is needed at runtime; because it has modules or content which is used, or because it references another module that does.
		/// </summary>
		public bool DescriptorNeededAtRuntime;

		/// <summary>
		/// Whether this descriptor is referenced non-optionally by something else; a project file or other plugin. This is recursively applied to the plugin's references.
		/// </summary>
		public bool DescriptorReferencedExplicitly;

		/// <summary>
		/// Chain of references to this plugin
		/// </summary>
		public ReferenceChain ReferenceChain { get; set; }

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="info">The static plugin information</param>
		/// <param name="referenceChain">Chain of references to this plugin</param>
		public UEBuildPlugin(PluginInfo info, ReferenceChain referenceChain)
		{
			Info = info;
			ReferenceChain = referenceChain;
		}

		/// <summary>
		/// Accessor for the name of this plugin
		/// </summary>
		public string Name => Info.Name;

		/// <summary>
		/// Accessor for the file for this plugin
		/// </summary>
		public FileReference File => Info.File;

		/// <summary>
		/// Accessor for the child files for this plugin
		/// </summary>
		public List<FileReference> ChildFiles => Info.ChildFiles;

		/// <summary>
		/// Accessor for the type of the plugin
		/// </summary>
		public PluginType Type => Info.Type;

		/// <summary>
		/// Accessor for this plugin's root directory
		/// </summary>
		public DirectoryReference Directory => Info.Directory;

		/// <summary>
		/// Accessor for this plugin's descriptor
		/// </summary>
		public PluginDescriptor Descriptor => Info.Descriptor;

		/// <summary>
		/// Returns the name of this plugin for debugging
		/// </summary>
		/// <returns>Name of the plugin</returns>
		public override string ToString()
		{
			return Info.Name;
		}

		/// <summary>
		/// Public entry point to validate a module
		/// </summary>
		/// <param name="logger"></param>
		/// <param name="rules"></param>
		/// <returns>true if there are any fatal errors</returns>
		public bool ValidatePlugin(ILogger logger, ReadOnlyTargetRules rules)
		{
			bool anyErrors = false;
			if (Dependencies != null)
			{
				foreach (UEBuildPlugin dependencyPlugin in Dependencies)
				{
					if (dependencyPlugin.Descriptor.IsSealed)
					{
						logger.LogError("Plugin '{PluginName}' cannot depend on plugin '{DependencyPluginName}' because it is sealed{DependencyChain}.", Name, dependencyPlugin.Name, GetDependencyChainSuffix(dependencyPlugin, rules));
						anyErrors = true;
					}
					else if (Descriptor.DisallowedPlugins != null && Descriptor.DisallowedPlugins.Contains(dependencyPlugin.Name))
					{
						logger.LogError("Plugin '{PluginName}' cannot depend on plugin '{DependencyPluginName}' because it is disallowed{DependencyChain}.", Name, dependencyPlugin.Name, GetDependencyChainSuffix(dependencyPlugin, rules));
						anyErrors = true;
					}
					else if (!String.IsNullOrEmpty(dependencyPlugin.Descriptor.DeprecatedEngineVersion))
					{
						logger.LogWarning("Plugin '{PluginName}' depends on plugin '{DependencyPluginName}'{DependencyChain} which was deprecated in {EngineVersion} and will soon be removed. Please update your dependencies.",
							Name, dependencyPlugin.Name, GetDependencyChainSuffix(dependencyPlugin, rules), dependencyPlugin.Descriptor.DeprecatedEngineVersion);
					}
				}
			}

			if (!String.IsNullOrEmpty(Descriptor.DeprecatedEngineVersion))
			{
				logger.LogWarning("Project '{ProjectName}' depends on plugin '{PluginName}' which was deprecated in {EngineVersion} and will soon be removed. Please update your dependencies.",
					rules.Name, Name, Descriptor.DeprecatedEngineVersion);
			}
			
			// Check that any plugins with the NoCode specifier do not contain modules.
			if (Descriptor.NoCode && Modules.Count != 0)
			{
				logger.LogError("Plugin '{PluginName}' cannot contain any code or modules. See the plugin descriptor property `NoCode`", Name);
				anyErrors = true;
			}

			return anyErrors;
		}

		/// <summary>
		/// Formats the chain of plugin references from this plugin to the given dependency for inclusion in a
		/// validation message, e.g. " (via dependency chain: PluginA -&gt; PluginB -&gt; PluginC)". Returns an empty
		/// string for direct dependencies, where the chain adds nothing over the two plugin names already in the
		/// message, or if no chain could be found.
		/// </summary>
		/// <param name="dependencyPlugin">The dependency to find a reference chain to</param>
		/// <param name="rules">The target being built, used to filter out ignored plugin references</param>
		/// <returns>Formatted dependency chain suffix, or an empty string</returns>
		private string GetDependencyChainSuffix(UEBuildPlugin dependencyPlugin, ReadOnlyTargetRules rules)
		{
			List<UEBuildPlugin>? chain = FindDependencyChain(dependencyPlugin, rules);
			if (chain == null || chain.Count <= 2)
			{
				return String.Empty;
			}
			return $" (via dependency chain: {String.Join(" -> ", chain.Select(x => x.Name))})";
		}

		/// <summary>
		/// Finds the shortest chain of plugin references from this plugin to the given dependency. Because
		/// <see cref="Dependencies"/> is the recursive set of dependencies, a plugin that fails validation against
		/// this plugin may be referenced several levels removed rather than directly; this walks the direct
		/// references declared in each plugin descriptor to recover the path.
		/// </summary>
		/// <param name="dependencyPlugin">The dependency to find a reference chain to</param>
		/// <param name="rules">The target being built, used to filter out ignored plugin references</param>
		/// <returns>Chain of plugins from this plugin to the dependency inclusive, or null if no chain was found</returns>
		private List<UEBuildPlugin>? FindDependencyChain(UEBuildPlugin dependencyPlugin, ReadOnlyTargetRules rules)
		{
			if (Dependencies == null)
			{
				return null;
			}

			Dictionary<string, UEBuildPlugin> nameToDependency = new(StringComparer.InvariantCultureIgnoreCase);
			foreach (UEBuildPlugin dependency in Dependencies)
			{
				nameToDependency.TryAdd(dependency.Name, dependency);
			}

			// Breadth-first search so the first path found is the shortest. Follow only reference edges that
			// AddPlugin would have followed when building the recursive dependency set.
			Dictionary<UEBuildPlugin, UEBuildPlugin?> pluginToReferencer = new() { { this, null } };
			Queue<UEBuildPlugin> queue = new();
			queue.Enqueue(this);
			while (queue.TryDequeue(out UEBuildPlugin? plugin))
			{
				if (plugin.Descriptor.Plugins == null)
				{
					continue;
				}
				foreach (PluginReferenceDescriptor reference in plugin.Descriptor.Plugins)
				{
					if (!reference.IsEnabledForPlatform(rules.Platform)
						|| !reference.IsEnabledForTargetConfiguration(rules.Configuration)
						|| !reference.IsEnabledForTarget(rules.Type)
						|| rules.ShouldIgnorePluginDependency(plugin.Info, reference))
					{
						continue;
					}
					if (!nameToDependency.TryGetValue(reference.Name, out UEBuildPlugin? nextPlugin) || pluginToReferencer.ContainsKey(nextPlugin))
					{
						continue;
					}
					pluginToReferencer.Add(nextPlugin, plugin);
					if (nextPlugin == dependencyPlugin)
					{
						List<UEBuildPlugin> chain = [];
						for (UEBuildPlugin? link = nextPlugin; link != null; link = pluginToReferencer[link])
						{
							chain.Add(link);
						}
						chain.Reverse();
						return chain;
					}
					queue.Enqueue(nextPlugin);
				}
			}
			return null;
		}
	}
}
