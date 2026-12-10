// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Diagnostics;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Where a plugin was loaded from
	/// </summary>
	public enum PluginLoadedFrom
	{
		/// <summary>
		/// Plugin is built-in to the engine
		/// </summary>
		Engine,

		/// <summary>
		/// Project-specific plugin, stored within a game project directory
		/// </summary>
		Project
	}

	/// <summary>
	/// Where a plugin was loaded from. The order of this enum is important; in the case of name collisions, larger-valued types will take precedence. Plugins of the same type may not be duplicated.
	/// </summary>
	public enum PluginType
	{
		/// <summary>
		/// Plugin is built-in to the engine
		/// </summary>
		Engine,

		/// <summary>
		/// Project-specific plugin, stored within a game project directory
		/// </summary>
		Project,

		/// <summary>
		/// Plugin found in an external directory (found in an AdditionalPluginDirectory listed in the project file, or referenced on the command line)
		/// </summary>
		External,

		/// <summary>
		/// Project-specific mod plugin
		/// </summary>
		Mod,
	}

	/// <summary>
	/// Information about a single plugin
	/// </summary>
	[DebuggerDisplay("\\{{File}\\}")]
	public class PluginInfo
	{
		/// <summary>
		/// Plugin name
		/// </summary>
		public string Name { get; }

		/// <summary>
		/// Path to the plugin
		/// </summary>
		public FileReference File { get; }

		/// <summary>
		/// Path to the plugin's root directory
		/// </summary>
		public DirectoryReference Directory { get; }

		/// <summary>
		/// Children plugin files that can be added to this plugin (platform extensions)
		/// </summary>
		public List<FileReference> ChildFiles { get; } = [];

		/// <summary>
		/// The plugin descriptor
		/// </summary>
		public PluginDescriptor Descriptor { get; set; }

		/// <summary>
		/// The type of this plugin
		/// </summary>
		public PluginType Type { get; set; }

		/// <summary>
		/// Used to indicate whether a plugin is being explicitly packaged via the -plugin command line
		/// </summary>
		public bool ExplicitPluginTarget { get; set; } = false;

		/// <summary>
		/// Constructs a PluginInfo object
		/// </summary>
		/// <param name="inFile">Path to the plugin descriptor</param>
		/// <param name="inType">The type of this plugin</param>
		public PluginInfo(FileReference inFile, PluginType inType)
		{
			Name = Path.GetFileNameWithoutExtension(inFile.FullName);
			File = inFile;
			Directory = File.Directory;
			Descriptor = PluginDescriptor.FromFile(File);
			Type = inType;
		}

		/// <summary>
		/// Determines whether the plugin should be enabled by default
		/// </summary>
		public bool IsEnabledByDefault(bool allowEnginePluginsEnabledByDefault)
		{
			if (Descriptor.EnabledByDefault.HasValue)
			{
				if (Descriptor.EnabledByDefault.Value)
				{
					return (LoadedFrom == PluginLoadedFrom.Project || allowEnginePluginsEnabledByDefault);
				}
				else
				{
					return false;
				}
			}
			else
			{
				return (LoadedFrom == PluginLoadedFrom.Project);
			}
		}

		/// <summary>
		/// Determines where the plugin was loaded from
		/// </summary>
		public PluginLoadedFrom LoadedFrom
		{
			get
			{
				if (Type == PluginType.Engine)
				{
					return PluginLoadedFrom.Engine;
				}
				else
				{
					return PluginLoadedFrom.Project;
				}
			}
		}
	}

	/// <summary>
	/// Represents a group of plugins all sharing the same name -- notionally all different versions of the same plugin.
	/// Since UE can only manage a single plugin of a given name (to avoid module conflicts, etc.), this object 
	/// prioritizes and bubbles up a single "choice" plugin from the set -- see `ChoiceVersion`.
	/// </summary>
	public class PluginSet
	{
		/// <summary>
		/// Shared name that all the plugins in the set go by.
		/// </summary>
		public string Name { get; }

		/// <summary>
		/// Unordered list of all the discovered plugins matching the above name.
		/// </summary>
		public List<PluginInfo> KnownVersions { get; } = [];

		/// <summary>
		/// Constructor which takes the specified PluginInfo and adds it to the set.
		/// </summary>
		/// <param name="firstPlugin">The fist plugin discovered for this set -- will automatically be prioritized as the "choice" plugin.</param>
		public PluginSet(PluginInfo firstPlugin)
		{
			Name = firstPlugin.Name;
			Add(firstPlugin, /*bPromoteToChoiceVersion =*/true);
		}

		/// <summary>
		/// Pushes the specified PluginInfo into the set, and optionally promotes it to the new "choice" version.
		/// </summary>
		/// <param name="plugin">The new plugin to add to this set (its name should match this set's name)</param>
		/// <param name="promoteToChoiceVersion">Whether or not to make this the new prioritized "choice" plugin in the set.</param>
		public void Add(PluginInfo plugin, bool promoteToChoiceVersion = true)
		{
			if (promoteToChoiceVersion || KnownVersions.Count == 0)
			{
				_indexOfChoiceVersion = KnownVersions.Count;
			}
			KnownVersions.Add(plugin);
		}

		/// <summary>
		/// The single plugin, out of the entire set, that we prioritize to be built and utilized by UE.
		/// </summary>
		public PluginInfo? ChoiceVersion
		{
			get
			{
				if (_indexOfChoiceVersion >= 0 && _indexOfChoiceVersion < KnownVersions.Count)
				{
					return KnownVersions[_indexOfChoiceVersion];
				}
				return null;
			}

			set
			{
				if (value == null)
				{
					throw new BuildException("Cannot manually set a PluginSet's ChoiceVersion to be null.");
				}
				else
				{
					_indexOfChoiceVersion = KnownVersions.FindIndex(x => x.File == value.File);
					if (_indexOfChoiceVersion == -1)
					{
						Add(value, /*bPromoteToChoiceVersion =*/ true);
					}
				}
			}
		}

		/// <summary>
		/// An index that we use to identify which plugin in the list is the prioritized "choice" version.
		/// </summary>
		private int _indexOfChoiceVersion = -1;
	}

	/// <summary>
	/// Class for enumerating plugin metadata
	/// </summary>
	public static class Plugins
	{
		/// <summary>
		/// Cache of plugins
		/// </summary>
		static ConcurrentDictionary<string, PluginInfo> s_pluginInfoCache = [];

		/// <summary>
		/// Cache of plugins under each directory
		/// </summary>
		static ConcurrentDictionary<DirectoryReference, Lazy<List<PluginInfo>>> s_pluginDirectoryCache = [];

#pragma warning disable CA1707 // Identifiers should not contain underscores - public facing API
		/// <summary>
		/// Invalidate cached plugin data so that we can pickup new things
		/// Warning: Will make subsequent plugin lookups and directory scans slow until the caches are repopulated
		/// </summary>
		public static void InvalidateCaches_SLOW()
		{
			s_pluginInfoCache = [];
			s_pluginDirectoryCache = [];
			PluginsBase.InvalidateCache_SLOW();
			DirectoryItem.ResetAllCachedInfo_SLOW();
		}
#pragma warning restore CA1707

		/// <summary>
		/// Add a means to retrieve a plugin to determine if it is present.
		/// </summary>
		/// <param name="pluginName">The name of the plugin.</param>
		/// <returns>The cached plugin info, or null if not found.</returns>
		public static PluginInfo? GetPlugin(string pluginName)
		{
			if (s_pluginInfoCache.TryGetValue(pluginName, out PluginInfo? plugin))
			{
				return plugin;
			}
			return null;
		}

		/// <summary>
		/// Returns a filtered list of plugins as a name:plugin dictionary to ensure that any game plugins override engine plugins with the same
		/// name, and otherwise that no two plugins with the same name exist. 
		/// </summary>
		/// <param name="plugins">List of plugins to filter</param>
		/// <returns>Filtered Dictionary of plugins</returns>
		public static Dictionary<string, PluginSet> ToFilteredDictionary(IEnumerable<PluginInfo> plugins)
		{
			Dictionary<string, PluginSet> nameToPluginInfos = new(StringComparer.OrdinalIgnoreCase);
			foreach (PluginInfo plugin in plugins)
			{
				PluginSet? existingPluginSet;
				if (!nameToPluginInfos.TryGetValue(plugin.Name, out existingPluginSet))
				{
					nameToPluginInfos.Add(plugin.Name, new PluginSet(plugin));
				}
				else if (plugin.Type > existingPluginSet.ChoiceVersion?.Type)
				{
					existingPluginSet.Add(plugin, /*bPromoteToChoiceVersion =*/true);
				}
				else
				{
					bool promoteToChoiceVersion = plugin.Descriptor.Version > existingPluginSet.ChoiceVersion?.Descriptor.Version;
					existingPluginSet.Add(plugin, promoteToChoiceVersion);
				}
			}
			return nameToPluginInfos;
		}

		/// <summary>
		/// Filters the list of plugins to ensure that any game plugins override engine plugins with the same name, and otherwise that no two
		/// plugins with the same name exist. 
		/// </summary>
		/// <param name="plugins">List of plugins to filter</param>
		/// <returns>Filtered list of plugins in the original order</returns>
		public static IEnumerable<PluginSet> FilterPlugins(IEnumerable<PluginInfo> plugins)
		{
			Dictionary<string, PluginSet> nameToPluginInfos = ToFilteredDictionary(plugins);
			return nameToPluginInfos.Values.AsEnumerable();
		}

		/// <summary>
		/// Read all the plugins available to a given project
		/// </summary>
		/// <param name="engineDir">Path to the engine directory</param>
		/// <param name="projectDir">Path to the project directory (or null)</param>
		/// <param name="additionalDirectories">List of additional directories to scan for available plugins</param>
		/// <returns>Sequence of PluginInfo objects, one for each discovered plugin</returns>
		public static List<PluginInfo> ReadAvailablePlugins(DirectoryReference engineDir, DirectoryReference? projectDir, List<DirectoryReference>? additionalDirectories)
		{
			// Read all the engine plugins
			List<PluginInfo> plugins = [.. ReadEnginePlugins(engineDir)];

			// Read all the project plugins
			if (projectDir != null)
			{
				plugins.AddRange(ReadProjectPlugins(projectDir));
			}

			// Scan for shared plugins in project specified additional directories
			if (additionalDirectories != null)
			{
				foreach (DirectoryReference additionalDirectory in additionalDirectories)
				{
					plugins.AddRange(ReadPluginsFromDirectory(additionalDirectory, "", PluginType.External));
				}
			}

			return plugins;
		}

		/// <summary>
		/// Read all the plugin descriptors under the given engine directory
		/// </summary>
		/// <param name="engineDirectory">The parent directory to look in.</param>
		/// <returns>Sequence of the found PluginInfo object.</returns>
		public static IReadOnlyList<PluginInfo> ReadEnginePlugins(DirectoryReference engineDirectory)
		{
			return ReadPluginsFromDirectory(engineDirectory, "Plugins", PluginType.Engine);
		}

		/// <summary>
		/// Read all the plugin descriptors under the given project directory
		/// </summary>
		/// <param name="projectDirectory">The parent directory to look in.</param>
		/// <returns>Sequence of the found PluginInfo object.</returns>
		public static IReadOnlyList<PluginInfo> ReadProjectPlugins(DirectoryReference projectDirectory)
		{
			List<PluginInfo> plugins =
			[
				.. ReadPluginsFromDirectory(projectDirectory, "Plugins", PluginType.Project),
				.. ReadPluginsFromDirectory(projectDirectory, "Mods", PluginType.Mod),
			];
			return plugins.AsReadOnly();
		}

		/// <summary>
		/// Read all of the plugins found in the project specified additional plugin directories
		/// </summary>
		/// <param name="additionalDirectory">The additional directory to scan</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>List of the found PluginInfo objects</returns>
		public static IReadOnlyList<PluginInfo> ReadAdditionalPlugins(DirectoryReference additionalDirectory, ILogger logger)
		{
			DirectoryReference fullPath = DirectoryReference.Combine(additionalDirectory, "");
			if (!DirectoryReference.Exists(fullPath))
			{
				logger.LogWarning("AdditionalPluginDirectory {FullPath} not found. Path should be relative to the project", fullPath);
			}
			return ReadPluginsFromDirectory(additionalDirectory, "", PluginType.External);
		}

		/// <summary>
		/// Determines whether the given suffix is valid for a child plugin
		/// </summary>
		/// <param name="suffix"></param>
		/// <returns>Whether the suffix is appopriate</returns>
		private static bool IsValidChildPluginSuffix(string suffix)
		{
			foreach (UnrealPlatformGroup group in UnrealPlatformGroup.GetValidGroups())
			{
				if (group.ToString().Equals(suffix, StringComparison.OrdinalIgnoreCase))
				{
					return true;
				}
			}

			foreach (UnrealTargetPlatform platform in UnrealTargetPlatform.GetValidPlatforms())
			{
				if (platform.ToString().Equals(suffix, StringComparison.OrdinalIgnoreCase))
				{
					return true;
				}
			}

			return false;
		}

		/// <summary>
		///  Attempt to merge a child plugin up into a parent plugin (via file naming scheme). Very little merging happens
		///  but it does allow for platform extensions to extend a plugin with module files
		/// </summary>
		/// <param name="plugins"></param>
		/// <param name="child">Child plugin that needs to merge to a main, parent plugin</param>
		/// <param name="filename">Child plugin's filename, used to determine the parent's name</param>
		private static void TryMergeWithParent(List<PluginInfo> plugins, PluginInfo child, FileReference filename)
		{
			// find the parent
			PluginInfo? parent = null;

			string filenameWithoutExtension = filename.GetFileNameWithoutAnyExtensions();
			int lastUnderscoreIndex = filenameWithoutExtension.LastIndexOf('_');

			string parentPluginName;
			if (lastUnderscoreIndex > 0 && lastUnderscoreIndex < filenameWithoutExtension.Length - 1)
			{
				parentPluginName = filenameWithoutExtension.Substring(0, lastUnderscoreIndex);
				parent = plugins.FirstOrDefault(x => x.Name.Equals(parentPluginName, StringComparison.OrdinalIgnoreCase) && x.LoadedFrom == child.LoadedFrom);
			}
			else
			{
				throw new BuildException("Platform extension plugin {0} was named improperly. It must be in the form <ParentPlugin>_<Platform>.uplugin", filename);
			}

			// did we find a parent plugin?
			if (parent == null)
			{
				throw new BuildException("Unable to find parent plugin {0} for platform extension plugin {1}. Make sure {0}.uplugin exists.", parentPluginName, filename);
			}

			// validate child plugin file name
			string platformName = filenameWithoutExtension.Substring(lastUnderscoreIndex + 1);
			if (!IsValidChildPluginSuffix(platformName))
			{
				Log.TraceWarningTask(filename, $"Ignoring child plugin: {child.File.GetFileName()} - Unknown suffix \"{platformName}\": expected valid platform or group.");
				return;
			}

			// The reason we need a lock here is because there could be multiple targets using the same plugins
			// and ReadPluginsFromDirectory can be called in parallel from multiple targets causing ChildPlugins
			// to be populated from different threads.. not the same ChildPlugins but some from each thread.
			lock (parent)
			{
				MergeWithParent(parent, child);
			}
		}
		private static void MergeWithParent(PluginInfo parent, PluginInfo child)
		{
			// add our uplugin file to the existing plugin to be used to search for modules later
			parent.ChildFiles.Add(child.File);

			// this should cause an error if it's invalid platform name
			//UnrealTargetPlatform Platform = UnrealTargetPlatform.Parse(PlatformName);

			// merge the supported platforms
			if (child.Descriptor.SupportedTargetPlatforms != null)
			{
				if (parent.Descriptor.SupportedTargetPlatforms == null)
				{
					parent.Descriptor.SupportedTargetPlatforms = child.Descriptor.SupportedTargetPlatforms;
				}
				else
				{
					parent.Descriptor.SupportedTargetPlatforms = [.. parent.Descriptor.SupportedTargetPlatforms.Union(child.Descriptor.SupportedTargetPlatforms)];
				}
			}

			// make sure we are allowed for any modules we list
			if (child.Descriptor.Modules != null)
			{
				if (parent.Descriptor.Modules == null)
				{
					parent.Descriptor.Modules = child.Descriptor.Modules;
				}
				else
				{
					foreach (ModuleDescriptor childModule in child.Descriptor.Modules)
					{
						ModuleDescriptor? parentModule = parent.Descriptor.Modules.FirstOrDefault(x => x.Name.Equals(childModule.Name, StringComparison.Ordinal) && x.Type == childModule.Type);
						if (parentModule != null)
						{
							// merge allow/deny lists (if the parent had a list, and child didn't specify a list, just add the child platform to the parent list - for allow/deny lists!)
							if (childModule.PlatformAllowList != null)
							{
								if (parentModule.PlatformAllowList == null)
								{
									parentModule.PlatformAllowList = childModule.PlatformAllowList;
								}
								else
								{
									parentModule.PlatformAllowList = [.. parentModule.PlatformAllowList.Union(childModule.PlatformAllowList)];
								}
							}
							if (childModule.PlatformDenyList != null)
							{
								if (parentModule.PlatformDenyList == null)
								{
									parentModule.PlatformDenyList = childModule.PlatformDenyList;
								}
								else
								{
									parentModule.PlatformDenyList = [.. parentModule.PlatformDenyList.Union(childModule.PlatformDenyList)];
								}
							}

							// merge platform architecture allow/deny lists
							static void MergePlatformArchitectureLists( Dictionary<UnrealTargetPlatform,List<UnrealArch>> parent, Dictionary<UnrealTargetPlatform,List<UnrealArch>> child)
							{
								foreach (KeyValuePair<UnrealTargetPlatform,List<UnrealArch>> pair in child)
								{
									if (!parent.TryGetValue(pair.Key, out List<UnrealArch>? archList))
									{
										parent[pair.Key] = pair.Value;
									}
									else
									{
										foreach (UnrealArch arch in pair.Value)
										{
											if (!archList.Contains(arch))
											{
												archList.Add(arch);
											}
										}
									}
								}
							}

							if (childModule.PlatformArchitectureAllowList != null)
							{
								if (parentModule.PlatformArchitectureAllowList == null)
								{
									parentModule.PlatformArchitectureAllowList = childModule.PlatformArchitectureAllowList;
								}
								else
								{
									MergePlatformArchitectureLists(parentModule.PlatformArchitectureAllowList, childModule.PlatformArchitectureAllowList);
								}
							}

							if (childModule.PlatformArchitectureDenyList != null)
							{
								if (parentModule.PlatformArchitectureDenyList == null)
								{
									parentModule.PlatformArchitectureDenyList = childModule.PlatformArchitectureDenyList;
								}
								else
								{
									MergePlatformArchitectureLists(parentModule.PlatformArchitectureDenyList, childModule.PlatformArchitectureDenyList);
								}
							}
						}
						else
						{
							parent.Descriptor.Modules.Add(childModule);
						}
					}
				}
			}

			// make sure we are allowed for any plugins we list
			if (child.Descriptor.Plugins != null)
			{
				if (parent.Descriptor.Plugins == null)
				{
					parent.Descriptor.Plugins = child.Descriptor.Plugins;
				}
				else
				{
					foreach (PluginReferenceDescriptor childPluginReference in child.Descriptor.Plugins)
					{
						PluginReferenceDescriptor? parentPluginReference = parent.Descriptor.Plugins.FirstOrDefault(x => x.Name.Equals(childPluginReference.Name, StringComparison.Ordinal));
						if (parentPluginReference != null)
						{
							// we only need to explicitly list the platform in an allow list if the parent also had an allow list (otherwise, we could mistakenly remove all other platforms)
							if (parentPluginReference.PlatformAllowList != null)
							{
								if (childPluginReference.PlatformAllowList != null)
								{
									parentPluginReference.PlatformAllowList = [.. parentPluginReference.PlatformAllowList.Union(childPluginReference.PlatformAllowList)];
								}
							}

							// if we want to deny a platform, add it even if the parent didn't have a deny list. this won't cause problems with other platforms
							if (childPluginReference.PlatformDenyList != null)
							{
								if (parentPluginReference.PlatformDenyList == null)
								{
									parentPluginReference.PlatformDenyList = childPluginReference.PlatformDenyList;
								}
								else
								{
									parentPluginReference.PlatformDenyList = [.. parentPluginReference.PlatformDenyList.Union(childPluginReference.PlatformDenyList)];
								}
							}
						}
						else
						{
							parent.Descriptor.Plugins.Add(childPluginReference);
						}
					}
				}
			}
			// @todo platplug: what else do we want to support merging?!?
		}

		/// <summary>
		/// Read all the plugin descriptors under the given directory
		/// </summary>
		/// <param name="rootDirectory">The directory to look in.</param>
		/// <param name="subdirectory">A subdirectory to look in in RootDirectory and any other Platform directories under Root</param>
		/// <param name="type">The plugin type</param>
		/// <returns>Sequence of the found PluginInfo object.</returns>
		public static IReadOnlyList<PluginInfo> ReadPluginsFromDirectory(DirectoryReference rootDirectory, string subdirectory, PluginType type)
		{
			DirectoryReference pluginDir = DirectoryReference.Combine(rootDirectory, subdirectory);

			return s_pluginDirectoryCache.GetOrAdd(pluginDir, new Lazy<List<PluginInfo>>(() =>
			{
				// look for directories in RootDirectory and and extension directories under RootDirectory
				List<DirectoryReference> rootDirectories = Unreal.GetExtensionDirs(rootDirectory, subdirectory);

				Dictionary<PluginInfo, FileReference> childPlugins = [];
				List<PluginInfo> allParentPlugins = [];

				// Create all in parallel
				ConcurrentDictionary<FileReference, PluginInfo> createdInfos = [];
				Parallel2.ForEach(rootDirectories.SelectMany(dir => PluginsBase.EnumeratePlugins(dir)), (pluginFileName) =>
				{
					createdInfos.TryAdd(pluginFileName, new PluginInfo(pluginFileName, type));
				});

				// Then add them properly sorted
				foreach (DirectoryReference dir in rootDirectories)
				{
					foreach (FileReference pluginFileName in PluginsBase.EnumeratePlugins(dir))
					{
						PluginInfo plugin = createdInfos[pluginFileName];

						// is there a parent to merge up into?
						if (plugin.Descriptor.IsPluginExtension)
						{
							childPlugins.Add(plugin, pluginFileName);
						}
						else
						{
							allParentPlugins.Add(plugin);
						}
					}
				}

				// now that all parent plugins are read in, we can let the children look up the parents
				foreach (KeyValuePair<PluginInfo, FileReference> pair in childPlugins)
				{
					TryMergeWithParent(allParentPlugins, pair.Key, pair.Value);
				}

				// Add to cache. Note that we TryAdd because there is a chance the plugin is already added through another RootDirectory
				// (VersePrototypes.uproject has AdditionalPluginDirectory set to a subdir of a plugin folder so PluginDirectoryCache will not catch that)
				foreach (PluginInfo plugin in allParentPlugins)
				{
					s_pluginInfoCache.TryAdd(plugin.Name, plugin);
				}
				return allParentPlugins;
			})).Value;
		}

		/// <summary>
		/// Determine if a plugin is enabled for a given project
		/// </summary>
		/// <param name="project">The project to check. May be null.</param>
		/// <param name="plugin">Information about the plugin</param>
		/// <param name="platform">The target platform</param>
		/// <param name="configuration">The target configuration</param>
		/// <param name="targetType">The type of target being built</param>
		/// <returns>True if the plugin should be enabled for this project</returns>
		public static bool IsPluginEnabledForTarget(PluginInfo plugin, ProjectDescriptor? project, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, TargetType targetType)
		{
			if (!plugin.Descriptor.SupportsTargetPlatform(platform))
			{
				return false;
			}

			bool allowEnginePluginsEnabledByDefault = (project == null || !project.DisableEnginePluginsByDefault);
			bool enabled = plugin.IsEnabledByDefault(allowEnginePluginsEnabledByDefault);
			if (project != null && project.Plugins != null)
			{
				foreach (PluginReferenceDescriptor pluginReference in project.Plugins)
				{
					if (String.Equals(pluginReference.Name, plugin.Name, StringComparison.OrdinalIgnoreCase) && !pluginReference.Optional)
					{
						enabled = pluginReference.IsEnabledForPlatform(platform) && pluginReference.IsEnabledForTargetConfiguration(configuration) && pluginReference.IsEnabledForTarget(targetType);
					}
				}
			}
			return enabled;
		}

		/// <summary>
		/// Determine if a plugin is enabled for a given project
		/// </summary>
		/// <param name="project">The project to check. May be null.</param>
		/// <param name="plugin">Information about the plugin</param>
		/// <param name="platform">The target platform</param>
		/// <param name="configuration">The target configuration</param>
		/// <param name="targetType">The type of target being built</param>
		/// <param name="requiresCookedData">Whether the target requires cooked data</param>
		/// <param name="architectures">The architectures being built</param>
		/// <returns>True if the plugin should be enabled for this project</returns>
		public static bool IsPluginCompiledForTarget(PluginInfo plugin, ProjectDescriptor project, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, TargetType targetType, bool requiresCookedData, UnrealArchitectures? architectures = null)
		{
			bool compiledForTarget = false;
			if (IsPluginEnabledForTarget(plugin, project, platform, configuration, targetType) && plugin.Descriptor.Modules != null)
			{
				bool buildDeveloperTools = (targetType == TargetType.Editor || targetType == TargetType.Program || (configuration != UnrealTargetConfiguration.Test && configuration != UnrealTargetConfiguration.Shipping));
				foreach (ModuleDescriptor module in plugin.Descriptor.Modules)
				{
					if (module.IsCompiledInConfiguration(platform, configuration, "", targetType, buildDeveloperTools, requiresCookedData, architectures))
					{
						compiledForTarget = true;
						break;
					}
				}
			}
			return compiledForTarget;
		}
	}
}
