// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// The type of host that can load a module
	/// </summary>
	public enum ModuleHostType
	{
		/// <summary>
		/// 
		/// </summary>
		Default,

		/// <summary>
		/// Any target using the UE runtime
		/// </summary>
		Runtime,

		/// <summary>
		/// Any target except for commandlet
		/// </summary>
		RuntimeNoCommandlet,

		/// <summary>
		/// Any target or program
		/// </summary>
		RuntimeAndProgram,

		/// <summary>
		/// Loaded only in cooked builds
		/// </summary>
		CookedOnly,

		/// <summary>
		/// Loaded only in uncooked builds
		/// </summary>
		UncookedOnly,

		/// <summary>
		/// Loaded only when the engine has support for developer tools enabled
		/// </summary>
		Developer,

		/// <summary>
		/// Loads on any targets where bBuildDeveloperTools is enabled
		/// </summary>
		DeveloperTool,

		/// <summary>
		/// Loaded only by the editor
		/// </summary>
		Editor,

		/// <summary>
		/// Loaded only by the editor, except when running commandlets
		/// </summary>
		EditorNoCommandlet,

		/// <summary>
		/// Loaded by the editor or program targets
		/// </summary>
		EditorAndProgram,

		/// <summary>
		/// Loaded only by programs
		/// </summary>
		Program,

		/// <summary>
		/// Loaded only by servers
		/// </summary>
		ServerOnly,

		/// <summary>
		/// Loaded only by clients, and commandlets, and editor....
		/// </summary>
		ClientOnly,

		/// <summary>
		/// Loaded only by clients and editor (editor can run PIE which is kinda a commandlet)
		/// </summary>
		ClientOnlyNoCommandlet,

		/// <summary>
		/// External module, should never be loaded automatically only referenced
		/// </summary>
		External,
	}

	/// <summary>
	/// Indicates when the engine should attempt to load this module
	/// </summary>
	public enum ModuleLoadingPhase
	{
		/// <summary>
		/// Loaded at the default loading point during startup (during engine init, after game modules are loaded.)
		/// </summary>
		Default,

		/// <summary>
		/// Right after the default phase
		/// </summary>
		PostDefault,

		/// <summary>
		/// Right before the default phase
		/// </summary>
		PreDefault,

		/// <summary>
		/// Loaded as soon as plugins can possibly be loaded (need GConfig)
		/// </summary>
		EarliestPossible,

		/// <summary>
		/// Loaded before the engine is fully initialized, immediately after the config system has been initialized.  Necessary only for very low-level hooks
		/// </summary>
		PostConfigInit,

		/// <summary>
		/// The first screen to be rendered after system splash screen
		/// </summary>
		PostSplashScreen,

		/// <summary>
		/// After PostConfigInit and before coreUobject initialized. used for early boot loading screens before the uobjects are initialized
		/// </summary>
		PreEarlyLoadingScreen,

		/// <summary>
		/// Loaded before the engine is fully initialized for modules that need to hook into the loading screen before it triggers
		/// </summary>
		PreLoadingScreen,

		/// <summary>
		/// After the engine has been initialized
		/// </summary>
		PostEngineInit,

		/// <summary>
		/// Do not automatically load this module
		/// </summary>
		None,
	}

	/// <summary>
	/// Class containing information about a code module
	/// </summary>
	[DebuggerDisplay("Name={Name}")]
	public class ModuleDescriptor
	{
		/// <summary>
		/// Name of this module
		/// </summary>
		public string Name { get; }

		/// <summary>
		/// Usage type of module
		/// </summary>
		public ModuleHostType Type { get; set; }

		/// <summary>
		/// When should the module be loaded during the startup sequence?  This is sort of an advanced setting.
		/// </summary>
		public ModuleLoadingPhase LoadingPhase { get; set; } = ModuleLoadingPhase.Default;

#pragma warning disable CA2227 // Collection properties should be read only - preserve user-facing API
		/// <summary>
		/// List of allowed platforms
		/// </summary>
		public List<UnrealTargetPlatform>? PlatformAllowList { get; set; }

		/// <summary>
		/// List of disallowed platforms
		/// </summary>
		public List<UnrealTargetPlatform>? PlatformDenyList { get; set; }
		
		/// <summary>
		/// Collection of allowed architectures per platform
		/// </summary>
		public Dictionary<UnrealTargetPlatform,List<UnrealArch>>? PlatformArchitectureAllowList { get; set; }

		/// <summary>
		/// Collection of disallowed architectures per platform
		/// </summary>
		public Dictionary<UnrealTargetPlatform,List<UnrealArch>>? PlatformArchitectureDenyList { get; set; }
#pragma warning restore CA2227

		/// <summary>
		/// List of allowed targets
		/// </summary>
		public TargetType[]? TargetAllowList { get; set; }

		/// <summary>
		/// List of disallowed targets
		/// </summary>
		public TargetType[]? TargetDenyList { get; set; }

		/// <summary>
		/// List of allowed target configurations
		/// </summary>
		public UnrealTargetConfiguration[]? TargetConfigurationAllowList { get; set; }

		/// <summary>
		/// List of disallowed target configurations
		/// </summary>
		public UnrealTargetConfiguration[]? TargetConfigurationDenyList { get; set; }

		/// <summary>
		/// List of allowed programs
		/// </summary>
		public string[]? ProgramAllowList { get; set; }

		/// <summary>
		/// List of disallowed programs
		/// </summary>
		public string[]? ProgramDenyList { get; set; }
		
		/// <summary>
		/// List of allowed game targets
		/// </summary>
		public string[]? GameTargetAllowList { get; set; }

		/// <summary>
		/// List of disallowed game targets
		/// </summary>
		public string[]? GameTargetDenyList { get; set; }

		/// <summary>
		/// List of additional dependencies for building this module.
		/// </summary>
		public string[]? AdditionalDependencies { get; set; }

		/// <summary>
		/// When true, an empty PlatformAllowList is interpreted as 'no platforms' with the expectation that explicit platforms will be added in plugin extensions */
		/// </summary>
		public bool HasExplicitPlatforms { get; set; }

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inName">Name of the module</param>
		/// <param name="inType">Type of target that can host this module</param>
		public ModuleDescriptor(string inName, ModuleHostType inType)
		{
			Name = inName;
			Type = inType;
		}

		/// <summary>
		/// Constructs a ModuleDescriptor from a Json object
		/// </summary>
		/// <param name="inObject"></param>
		/// <param name="jsonFilePath"></param>
		/// <returns>The new module descriptor</returns>
		public static ModuleDescriptor FromJsonObject(JsonObject inObject, FileReference jsonFilePath)
		{
			ModuleDescriptor module = new(inObject.GetStringField("Name"), inObject.GetEnumField<ModuleHostType>("Type"));

			ModuleLoadingPhase loadingPhase;
			if (inObject.TryGetEnumField<ModuleLoadingPhase>("LoadingPhase", out loadingPhase))
			{
				module.LoadingPhase = loadingPhase;
			}

			try
			{
				string[]? platformAllowList;
				// it's important we default to null, and don't have an empty allow list by default, because that will indicate that no
				// platforms should be compiled (see IsCompiledInConfiguration(), it only checks for null, not length)
				module.PlatformAllowList = null;
				if (inObject.TryGetStringArrayFieldWithDeprecatedFallback("PlatformAllowList", "WhitelistPlatforms", out platformAllowList))
				{
					module.PlatformAllowList = [];
					foreach (string targetPlatformName in platformAllowList)
					{
						UnrealTargetPlatform platform;
						if (UnrealTargetPlatform.TryParse(targetPlatformName, out platform))
						{
							module.PlatformAllowList.Add(platform);
						}
						else if ( !PluginDescriptor.IsAllowableMissingPlatform(targetPlatformName, jsonFilePath.Directory) )
						{
							Log.TraceWarningTask(jsonFilePath, $"Unknown platform {targetPlatformName} while parsing allow list for module descriptor {module.Name}");
						}
					}
				}

				string[]? platformDenyList;
				if (inObject.TryGetStringArrayFieldWithDeprecatedFallback("PlatformDenyList", "BlacklistPlatforms", out platformDenyList))
				{
					module.PlatformDenyList = [];
					foreach (string targetPlatformName in platformDenyList)
					{
						UnrealTargetPlatform platform;
						if (UnrealTargetPlatform.TryParse(targetPlatformName, out platform))
						{
							module.PlatformDenyList.Add(platform);
						}
						else if ( !PluginDescriptor.IsAllowableMissingPlatform(targetPlatformName, jsonFilePath.Directory) )
						{
							Log.TraceWarningTask(jsonFilePath, $"Unknown platform {targetPlatformName} while parsing deny list for module descriptor {module.Name}");
						}
					}
				}

				
				Dictionary<UnrealTargetPlatform,List<UnrealArch>> ParsePlatformArchitectureList( string[] platformArchitectureList )
				{
					Dictionary<UnrealTargetPlatform,List<UnrealArch>> result = [];

					foreach (string platformArchitecture in platformArchitectureList)
					{
						string[] pair = platformArchitecture.Split(':');
						if (pair.Length != 2)
						{
							Log.TraceWarningTask(jsonFilePath, $"Malformed Platform:Architecture pair : {platformArchitecture} while parsing platform architecture list for module descriptor {module.Name}");
							continue;
						}

						UnrealTargetPlatform platform;
						if (!UnrealTargetPlatform.TryParse(pair[0], out platform))
						{
							if ( !PluginDescriptor.IsAllowableMissingPlatform(pair[0], jsonFilePath.Directory) )
							{
								Log.TraceWarningTask(jsonFilePath, $"Unknown platform {pair[0]} while parsing platform architecture list for module descriptor {module.Name}");
							}
							continue;
						}

						UnrealArch architecture;
						if (!UnrealArch.TryParse(pair[1], out architecture))
						{
							Log.TraceWarningTask(jsonFilePath, $"Unknown architecture {pair[1]} while parsing platform architecture list for module descriptor {module.Name}");
							continue;
						}

						if (result.TryGetValue(platform, out List<UnrealArch>? value))
						{
							value.Add(architecture);
						}
						else
						{
							result.Add(platform, [architecture]);
						}
					}

					return result;

				}

				if (inObject.TryGetStringArrayField("PlatformArchitectureAllowList", out string[]? platformArchitectureAllowList ))
				{
					module.PlatformArchitectureAllowList = ParsePlatformArchitectureList(platformArchitectureAllowList);
				}

				if (inObject.TryGetStringArrayField("PlatformArchitectureDenyList", out string[]? platformArchitectureDenyList ))
				{
					module.PlatformArchitectureDenyList = ParsePlatformArchitectureList(platformArchitectureDenyList);
				}

				module.TargetAllowList = inObject.GetEnumArrayFieldWithDeprecatedFallback<TargetType>("TargetAllowList", "WhitelistTargets");
				module.TargetDenyList = inObject.GetEnumArrayFieldWithDeprecatedFallback<TargetType>("TargetDenyList", "BlacklistTargets");
				module.TargetConfigurationAllowList = inObject.GetEnumArrayFieldWithDeprecatedFallback<UnrealTargetConfiguration>("TargetConfigurationAllowList", "WhitelistTargetConfigurations");
				module.TargetConfigurationDenyList = inObject.GetEnumArrayFieldWithDeprecatedFallback<UnrealTargetConfiguration>("TargetConfigurationDenyList", "BlacklistTargetConfigurations");
			}
			catch (BuildException ex)
			{
				ExceptionUtils.AddContext(ex, "while parsing module descriptor '{0}'", module.Name);
				throw;
			}

			string[]? programAllowList;
			if (inObject.TryGetStringArrayFieldWithDeprecatedFallback("ProgramAllowList", "WhitelistPrograms", out programAllowList))
			{
				module.ProgramAllowList = programAllowList;
			}

			string[]? programDenyList;
			if (inObject.TryGetStringArrayFieldWithDeprecatedFallback("ProgramDenyList", "BlacklistPrograms", out programDenyList))
			{
				module.ProgramDenyList = programDenyList;
			}
			
			string[]? gameTargetAllowList;
			if (inObject.TryGetStringArrayField("GameTargetAllowList", out gameTargetAllowList))
			{
				module.GameTargetAllowList = gameTargetAllowList;
			}

			string[]? gameTargetDenyList;
			if (inObject.TryGetStringArrayField("GameTargetDenyList", out gameTargetDenyList))
			{
				module.GameTargetDenyList = gameTargetDenyList;
			}
			
			string[]? additionalDependencies;
			if (inObject.TryGetStringArrayField("AdditionalDependencies", out additionalDependencies))
			{
				module.AdditionalDependencies = additionalDependencies;
			}

			bool hasExplicitPlatforms;
			if (inObject.TryGetBoolField("HasExplicitPlatforms", out hasExplicitPlatforms))
			{
				module.HasExplicitPlatforms = hasExplicitPlatforms;
			}

			return module;
		}

		/// <summary>
		/// Write this module to a JsonWriter
		/// </summary>
		/// <param name="writer">Writer to output to</param>
		void Write(JsonWriter writer)
		{
			writer.WriteObjectStart();
			writer.WriteValue("Name", Name);
			writer.WriteValue("Type", Type.ToString());
			writer.WriteValue("LoadingPhase", LoadingPhase.ToString());
			// important note: we don't check the length of the platform allow list, because if an unknown platform was read in, but was not valid, the 
			// list will exist but be empty. We don't want to remove the allow list completely, because that would allow this module on all platforms,
			// which will not be the desired effect
			if (PlatformAllowList != null)
			{
				writer.WriteArrayStart("PlatformAllowList");
				foreach (UnrealTargetPlatform platform in PlatformAllowList)
				{
					writer.WriteValue(platform.ToString());
				}
				writer.WriteArrayEnd();
			}
			if (PlatformDenyList != null && PlatformDenyList.Count > 0)
			{
				writer.WriteArrayStart("PlatformDenyList");
				foreach (UnrealTargetPlatform platform in PlatformDenyList)
				{
					writer.WriteValue(platform.ToString());
				}
				writer.WriteArrayEnd();
			}
			if (PlatformArchitectureAllowList != null && PlatformArchitectureAllowList.Count > 0)
			{
				writer.WriteArrayStart("PlatformArchitectureAllowList");
				foreach (string platformArchitecture in PlatformArchitectureAllowList.SelectMany( pair => pair.Value.Select( arch => $"{pair.Key}:{arch}" ) ))
				{
					writer.WriteValue(platformArchitecture);
				}
				writer.WriteArrayEnd();
			}
			if (PlatformArchitectureDenyList != null && PlatformArchitectureDenyList.Count > 0)
			{
				writer.WriteArrayStart("PlatformArchitectureDenyList");
				foreach (string platformArchitecture in PlatformArchitectureDenyList.SelectMany( pair => pair.Value.Select( arch => $"{pair.Key}:{arch}" ) ))
				{
					writer.WriteValue(platformArchitecture);
				}
				writer.WriteArrayEnd();
			}
			if (TargetAllowList != null && TargetAllowList.Length > 0)
			{
				writer.WriteArrayStart("TargetAllowList");
				foreach (TargetType target in TargetAllowList)
				{
					writer.WriteValue(target.ToString());
				}
				writer.WriteArrayEnd();
			}
			if (TargetDenyList != null && TargetDenyList.Length > 0)
			{
				writer.WriteArrayStart("TargetDenyList");
				foreach (TargetType target in TargetDenyList)
				{
					writer.WriteValue(target.ToString());
				}
				writer.WriteArrayEnd();
			}
			if (TargetConfigurationAllowList != null && TargetConfigurationAllowList.Length > 0)
			{
				writer.WriteArrayStart("TargetConfigurationAllowList");
				foreach (UnrealTargetConfiguration config in TargetConfigurationAllowList)
				{
					writer.WriteValue(config.ToString());
				}
				writer.WriteArrayEnd();
			}
			if (TargetConfigurationDenyList != null && TargetConfigurationDenyList.Length > 0)
			{
				writer.WriteArrayStart("TargetConfigurationDenyList");
				foreach (UnrealTargetConfiguration config in TargetConfigurationDenyList)
				{
					writer.WriteValue(config.ToString());
				}
				writer.WriteArrayEnd();
			}
			if (ProgramAllowList != null && ProgramAllowList.Length > 0)
			{
				writer.WriteStringArrayField("ProgramAllowList", ProgramAllowList);
			}
			if (ProgramDenyList != null && ProgramDenyList.Length > 0)
			{
				writer.WriteStringArrayField("ProgramDenyList", ProgramDenyList);
			}
			if (GameTargetAllowList != null && GameTargetAllowList.Length > 0)
			{
				writer.WriteStringArrayField("GameTargetAllowList", GameTargetAllowList);
			}
			if (GameTargetDenyList != null && GameTargetDenyList.Length > 0)
			{
				writer.WriteStringArrayField("GameTargetDenyList", GameTargetDenyList);
			}	
			if (AdditionalDependencies != null && AdditionalDependencies.Length > 0)
			{
				writer.WriteArrayStart("AdditionalDependencies");
				foreach (string additionalDependency in AdditionalDependencies)
				{
					writer.WriteValue(additionalDependency);
				}
				writer.WriteArrayEnd();
			}
			if (HasExplicitPlatforms)
			{
				writer.WriteValue("HasExplicitPlatforms", HasExplicitPlatforms);
			}
			writer.WriteObjectEnd();
		}

		JsonObject ToJsonObject()
		{
			JsonObject moduleObject = new();
			moduleObject.AddOrSetFieldValue("Name", Name);
			moduleObject.AddOrSetFieldValue("Type", Type.ToString());
			moduleObject.AddOrSetFieldValue("LoadingPhase", LoadingPhase.ToString());
			// important note: we don't check the length of the platform allow list, because if an unknown platform was read in, but was not valid, the 
			// list will exist but be empty. We don't want to remove the allow list completely, because that would allow this module on all platforms,
			// which will not be the desired effect
			if (PlatformAllowList != null)
			{
				string[] platformAllowListStringArray = [.. PlatformAllowList.Select(x => x.ToString())];
				moduleObject.AddOrSetFieldValue("PlatformAllowList", platformAllowListStringArray);
			}
			if (PlatformDenyList != null && PlatformDenyList.Count > 0)
			{
				string[] platformDenyListStringArray = [.. PlatformDenyList.Select(x => x.ToString())];
				moduleObject.AddOrSetFieldValue("PlatformDenyList", platformDenyListStringArray);
			}
			if (PlatformArchitectureAllowList != null && PlatformArchitectureAllowList.Count > 0)
			{
				string[] platformArchitectureStringArray = [.. PlatformArchitectureAllowList.SelectMany( pair => pair.Value.Select( arch => $"{pair.Key}:{arch}" ) )];
				moduleObject.AddOrSetFieldValue("PlatformArchitectureAllowList", platformArchitectureStringArray);
			}
			if (PlatformArchitectureDenyList != null)
			{
				string[] platformArchitectureStringArray = [.. PlatformArchitectureDenyList.SelectMany( pair => pair.Value.Select( arch => $"{pair.Key}:{arch}" ) )];
				moduleObject.AddOrSetFieldValue("PlatformArchitectureDenyList", platformArchitectureStringArray);
			}
			if (TargetAllowList != null && TargetAllowList.Length > 0)
			{
				string[] targetAllowListStringArray = [.. TargetAllowList.Select(x => x.ToString())];
				moduleObject.AddOrSetFieldValue("TargetAllowList", targetAllowListStringArray);
			}
			if (TargetDenyList != null && TargetDenyList.Length > 0)
			{
				string[] targetDenyListStringArray = [.. TargetDenyList.Select(x => x.ToString())];
				moduleObject.AddOrSetFieldValue("TargetDenyList", targetDenyListStringArray);
			}
			if (TargetConfigurationAllowList != null && TargetConfigurationAllowList.Length > 0)
			{
				string[] targetConfigurationAllowListStringArray = [.. TargetConfigurationAllowList.Select(x => x.ToString())];
				moduleObject.AddOrSetFieldValue("TargetConfigurationAllowList", targetConfigurationAllowListStringArray);
			}
			if (TargetConfigurationDenyList != null && TargetConfigurationDenyList.Length > 0)
			{
				string[] targetConfigurationDenyListStringArray = [.. TargetConfigurationDenyList.Select(x => x.ToString())];
				moduleObject.AddOrSetFieldValue("TargetConfigurationDenyList", targetConfigurationDenyListStringArray);
			}
			if (ProgramAllowList != null && ProgramAllowList.Length > 0)
			{
				moduleObject.AddOrSetFieldValue("ProgramAllowList", ProgramAllowList);
			}
			if (ProgramDenyList != null && ProgramDenyList.Length > 0)
			{
				moduleObject.AddOrSetFieldValue("ProgramDenyList", ProgramDenyList);
			}
			if (AdditionalDependencies != null && AdditionalDependencies.Length > 0)
			{
				moduleObject.AddOrSetFieldValue("AdditionalDependencies", AdditionalDependencies);
			}
			if (HasExplicitPlatforms)
			{
				moduleObject.AddOrSetFieldValue("HasExplicitPlatforms", HasExplicitPlatforms);
			}
			return moduleObject;
		}

		/// <summary>
		/// Write an array of module descriptors
		/// </summary>
		/// <param name="writer">The Json writer to output to</param>
		/// <param name="name">Name of the array</param>
		/// <param name="modules">Array of modules</param>
		public static void WriteArray(JsonWriter writer, string name, ModuleDescriptor[]? modules)
		{
			if (modules != null && modules.Length > 0)
			{
				writer.WriteArrayStart(name);
				foreach (ModuleDescriptor module in modules)
				{
					module.Write(writer);
				}
				writer.WriteArrayEnd();
			}
		}

		/// <summary>
		/// Updates a JsonObject with an array of module descriptors 
		/// </summary>
		/// <param name="inObject">The JsonObject to update.</param>
		/// <param name="name">Name of the array</param>
		/// <param name="modules">Array of modules</param>
		public static void UpdateJson(JsonObject inObject, string name, ModuleDescriptor[]? modules)
		{
			if (modules != null && modules.Length > 0)
			{
				JsonObject[] jsonObjects = [.. modules.Select(x => x.ToJsonObject())];
				inObject.AddOrSetFieldValue(name, jsonObjects);
			}
		}

		/// <summary>
		/// Produces any warnings and errors for the module settings
		/// </summary>
		/// <param name="file">File containing the module declaration</param>
		public void Validate(FileReference file)
		{
			if (Type == ModuleHostType.Developer)
			{
				Log.TraceWarningOnce("The 'Developer' module type has been deprecated in 4.24. Use 'DeveloperTool' for modules that can be loaded by game/client/server targets in non-shipping configurations, or 'UncookedOnly' for modules that should only be loaded by uncooked editor and program targets (eg. modules containing blueprint nodes)");
				Log.TraceWarningOnce(file, "The 'Developer' module type has been deprecated in 4.24.");
			}
		}

		/// <summary>
		/// Determines whether the given plugin module is part of the current build.
		/// </summary>
		/// <param name="platform">The platform being compiled for</param>
		/// <param name="configuration">The target configuration being compiled for</param>
		/// <param name="targetName">Name of the target being built</param>
		/// <param name="targetType">The type of the target being compiled</param>
		/// <param name="buildDeveloperTools">Whether the configuration includes developer tools (typically UEBuildConfiguration.bBuildDeveloperTools for UBT callers)</param>
		/// <param name="buildRequiresCookedData">Whether the configuration requires cooked content (typically UEBuildConfiguration.bBuildRequiresCookedData for UBT callers)</param>
		/// <param name="architectures">The architectures being compiled</param>
		public bool IsCompiledInConfiguration(UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, string targetName, TargetType targetType, bool buildDeveloperTools, bool buildRequiresCookedData, UnrealArchitectures? architectures = null)
		{
			return IsCompiledInConfiguration(platform, configuration, targetName, targetType, buildDeveloperTools, buildRequiresCookedData, architectures, out string? _);
		}

		/// <summary>
		/// Determines whether the given plugin module is part of the current build.
		/// </summary>
		/// <param name="platform">The platform being compiled for</param>
		/// <param name="configuration">The target configuration being compiled for</param>
		/// <param name="targetName">Name of the target being built</param>
		/// <param name="targetType">The type of the target being compiled</param>
		/// <param name="buildDeveloperTools">Whether the configuration includes developer tools (typically UEBuildConfiguration.bBuildDeveloperTools for UBT callers)</param>
		/// <param name="buildRequiresCookedData">Whether the configuration requires cooked content (typically UEBuildConfiguration.bBuildRequiresCookedData for UBT callers)</param>
		/// <param name="architectures">The architectures being compiled</param>
		/// <param name="invalidReason">Out parameter, reason why this plugin module is invalid</param>
		public bool IsCompiledInConfiguration(UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, string targetName, TargetType targetType, bool buildDeveloperTools, bool buildRequiresCookedData, UnrealArchitectures? architectures, [NotNullWhen(false)] out string? invalidReason)
		{
			// Check the platform is allowed
			// important note: we don't check the length of the platform allow list, because if an unknown platform was read in, but was not valid, the 
			// list will exist but be empty. In this case, we need to disallow all platforms from building, otherwise, build errors will occur when
			// it starts compiling for _all_ platforms. This means we don't need to check HasExplicitPlatforms either

			if (PlatformAllowList != null && !PlatformAllowList.Contains(platform))
			{
				invalidReason = $"PlatformAllowList does not include {platform}";
				return false;
			}

			// Check the platform is not denied
			if (PlatformDenyList != null && PlatformDenyList.Contains(platform))
			{
				invalidReason = $"PlatformDenyList includes {platform}";
				return false;
			}

			// Check the architecture is allowed
			if (architectures != null && !architectures.bIsMultiArch && PlatformArchitectureAllowList != null && PlatformArchitectureAllowList.TryGetValue(platform, out List<UnrealArch>? allowedArchitectures) && !allowedArchitectures.Contains(architectures.SingleArchitecture))
			{
				invalidReason = $"PlatformArchitectureAllowList does not include {platform}:{architectures.SingleArchitecture}";
				return false;
			}

			// check the architecture is not denied
			if (architectures != null && architectures.bIsMultiArch && PlatformArchitectureDenyList != null && PlatformArchitectureDenyList.ContainsKey(platform))
			{
				throw new Exception($"PlatformArchitectureDenyList does not support {platform} Multi-architecture builds ({Name})");
			}
			if (architectures != null && !architectures.bIsMultiArch && PlatformArchitectureDenyList != null && PlatformArchitectureDenyList.TryGetValue(platform, out List<UnrealArch>? deniedArchitectures) && deniedArchitectures.Contains(architectures.SingleArchitecture))
			{
				invalidReason = $"PlatformArchitectureDenyList includes {platform}:{architectures.SingleArchitecture}";
				return false;
			}

			// Check the target is allowed
			if (TargetAllowList != null && TargetAllowList.Length > 0 && !TargetAllowList.Contains(targetType))
			{
				invalidReason = $"TargetAllowList does not include {targetType}";
				return false;
			}

			// Check the target is not denied
			if (TargetDenyList != null && TargetDenyList.Contains(targetType))
			{
				invalidReason = $"PlatformDenyList includes {targetType}";
				return false;
			}

			// Check the target configuration is allowed
			if (TargetConfigurationAllowList != null && TargetConfigurationAllowList.Length > 0 && !TargetConfigurationAllowList.Contains(configuration))
			{
				invalidReason = $"TargetConfigurationAllowList does not include {configuration}";
				return false;
			}

			// Check the target configuration is not denied
			if (TargetConfigurationDenyList != null && TargetConfigurationDenyList.Contains(configuration))
			{
				invalidReason = $"TargetConfigurationDenyList includes {configuration}";
				return false;
			}

			if (targetType == TargetType.Program)
			{
				// Check the program name is on the allow list. Note that this behavior is slightly different to other allow/deny checks; we will allow a module of any type if it's explicitly allowed for this program.
				if (ProgramAllowList != null && ProgramAllowList.Length > 0)
				{
					if (!ProgramAllowList.Contains(targetName))
					{
						invalidReason = $"ProgramAllowList does not include {targetName}";
						return false;
					}
					invalidReason = null;
					return true;
				}

				// Check the program name is not denied
				if (ProgramDenyList != null && ProgramDenyList.Contains(targetName))
				{
					invalidReason = $"ProgramDenyList includes {targetName}";
					return false;
				}
			}
			else 
			{
				// Check that the TargetName is allowed
				if (GameTargetAllowList != null && GameTargetAllowList.Length > 0 && !GameTargetAllowList.Contains(targetName))
				{
					invalidReason = $"GameTargetAllowList does not include {targetName}";
					return false;
				}
				
				// Check that the TargetName is not denied
				if (GameTargetDenyList != null && GameTargetDenyList.Contains(targetName))
				{
					invalidReason = $"GameTargetDenyList includes {targetName}";
					return false;
				}
			}

			// Check the module is compatible with this target.
			invalidReason = $"Module Type {Type} not supported for Target Type {targetType}";
			switch (Type)
			{
				case ModuleHostType.Runtime:
				case ModuleHostType.RuntimeNoCommandlet:
					return targetType != TargetType.Program;
				case ModuleHostType.RuntimeAndProgram:
					return true;
				case ModuleHostType.CookedOnly:
					return buildRequiresCookedData;
				case ModuleHostType.UncookedOnly:
					return !buildRequiresCookedData;
				case ModuleHostType.Developer:
					return targetType == TargetType.Editor || targetType == TargetType.Program;
				case ModuleHostType.DeveloperTool:
					return buildDeveloperTools;
				case ModuleHostType.Editor:
				case ModuleHostType.EditorNoCommandlet:
					return targetType == TargetType.Editor;
				case ModuleHostType.EditorAndProgram:
					return targetType == TargetType.Editor || targetType == TargetType.Program;
				case ModuleHostType.Program:
					return targetType == TargetType.Program;
				case ModuleHostType.ServerOnly:
					return targetType != TargetType.Program && targetType != TargetType.Client;
				case ModuleHostType.ClientOnly:
				case ModuleHostType.ClientOnlyNoCommandlet:
					return targetType != TargetType.Program && targetType != TargetType.Server;
			}

			return false;
		}
	}
}
