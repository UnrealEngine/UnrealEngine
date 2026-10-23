// Copyright Epic Games, Inc. All Rights Reserved.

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
		public readonly string Name;

		/// <summary>
		/// Usage type of module
		/// </summary>
		public ModuleHostType Type;

		/// <summary>
		/// When should the module be loaded during the startup sequence?  This is sort of an advanced setting.
		/// </summary>
		public ModuleLoadingPhase LoadingPhase = ModuleLoadingPhase.Default;

		/// <summary>
		/// List of allowed platforms
		/// </summary>
		public List<UnrealTargetPlatform>? PlatformAllowList;

		/// <summary>
		/// List of disallowed platforms
		/// </summary>
		public List<UnrealTargetPlatform>? PlatformDenyList;
		
		/// <summary>
		/// Collection of allowed architectures per platform
		/// </summary>
		public Dictionary<UnrealTargetPlatform,List<UnrealArch>>? PlatformArchitectureAllowList;

		/// <summary>
		/// Collection of disallowed architectures per platform
		/// </summary>
		public Dictionary<UnrealTargetPlatform,List<UnrealArch>>? PlatformArchitectureDenyList;

		/// <summary>
		/// List of allowed targets
		/// </summary>
		public TargetType[]? TargetAllowList;

		/// <summary>
		/// List of disallowed targets
		/// </summary>
		public TargetType[]? TargetDenyList;

		/// <summary>
		/// List of allowed target configurations
		/// </summary>
		public UnrealTargetConfiguration[]? TargetConfigurationAllowList;

		/// <summary>
		/// List of disallowed target configurations
		/// </summary>
		public UnrealTargetConfiguration[]? TargetConfigurationDenyList;

		/// <summary>
		/// List of allowed programs
		/// </summary>
		public string[]? ProgramAllowList;

		/// <summary>
		/// List of disallowed programs
		/// </summary>
		public string[]? ProgramDenyList;
		
		/// <summary>
		/// List of allowed game targets
		/// </summary>
		public string[]? GameTargetAllowList;

		/// <summary>
		/// List of disallowed game targets
		/// </summary>
		public string[]? GameTargetDenyList;

		/// <summary>
		/// List of additional dependencies for building this module.
		/// </summary>
		public string[]? AdditionalDependencies;

		/// <summary>
		/// When true, an empty PlatformAllowList is interpreted as 'no platforms' with the expectation that explicit platforms will be added in plugin extensions */
		/// </summary>
		public bool bHasExplicitPlatforms;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="InName">Name of the module</param>
		/// <param name="InType">Type of target that can host this module</param>
		public ModuleDescriptor(string InName, ModuleHostType InType)
		{
			Name = InName;
			Type = InType;
		}

		/// <summary>
		/// Constructs a ModuleDescriptor from a Json object
		/// </summary>
		/// <param name="InObject"></param>
		/// <param name="JsonFilePath"></param>
		/// <returns>The new module descriptor</returns>
		public static ModuleDescriptor FromJsonObject(JsonObject InObject, FileReference JsonFilePath)
		{
			ModuleDescriptor module = new(InObject.GetStringField("Name"), InObject.GetEnumField<ModuleHostType>("Type"));

			ModuleLoadingPhase loadingPhase;
			if (InObject.TryGetEnumField<ModuleLoadingPhase>("LoadingPhase", out loadingPhase))
			{
				module.LoadingPhase = loadingPhase;
			}

			try
			{
				string[]? platformAllowList;
				// it's important we default to null, and don't have an empty allow list by default, because that will indicate that no
				// platforms should be compiled (see IsCompiledInConfiguration(), it only checks for null, not length)
				module.PlatformAllowList = null;
				if (InObject.TryGetStringArrayFieldWithDeprecatedFallback("PlatformAllowList", "WhitelistPlatforms", out platformAllowList))
				{
					module.PlatformAllowList = [];
					foreach (string targetPlatformName in platformAllowList)
					{
						UnrealTargetPlatform platform;
						if (UnrealTargetPlatform.TryParse(targetPlatformName, out platform))
						{
							module.PlatformAllowList.Add(platform);
						}
						else if ( !PluginDescriptor.IsAllowableMissingPlatform(targetPlatformName, JsonFilePath.Directory) )
						{
							Log.TraceWarningTask(JsonFilePath, $"Unknown platform {targetPlatformName} while parsing allow list for module descriptor {module.Name}");
						}
					}
				}

				string[]? platformDenyList;
				if (InObject.TryGetStringArrayFieldWithDeprecatedFallback("PlatformDenyList", "BlacklistPlatforms", out platformDenyList))
				{
					module.PlatformDenyList = [];
					foreach (string targetPlatformName in platformDenyList)
					{
						UnrealTargetPlatform platform;
						if (UnrealTargetPlatform.TryParse(targetPlatformName, out platform))
						{
							module.PlatformDenyList.Add(platform);
						}
						else if ( !PluginDescriptor.IsAllowableMissingPlatform(targetPlatformName, JsonFilePath.Directory) )
						{
							Log.TraceWarningTask(JsonFilePath, $"Unknown platform {targetPlatformName} while parsing deny list for module descriptor {module.Name}");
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
							Log.TraceWarningTask(JsonFilePath, $"Malformed Platform:Architecture pair : {platformArchitecture} while parsing platform architecture list for module descriptor {module.Name}");
							continue;
						}

						UnrealTargetPlatform platform;
						if (!UnrealTargetPlatform.TryParse(pair[0], out platform))
						{
							if ( !PluginDescriptor.IsAllowableMissingPlatform(pair[0], JsonFilePath.Directory) )
							{
								Log.TraceWarningTask(JsonFilePath, $"Unknown platform {pair[0]} while parsing platform architecture list for module descriptor {module.Name}");
							}
							continue;
						}

						UnrealArch architecture;
						if (!UnrealArch.TryParse(pair[1], out architecture))
						{
							Log.TraceWarningTask(JsonFilePath, $"Unknown architecture {pair[1]} while parsing platform architecture list for module descriptor {module.Name}");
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

				if (InObject.TryGetStringArrayField("PlatformArchitectureAllowList", out string[]? platformArchitectureAllowList ))
				{
					module.PlatformArchitectureAllowList = ParsePlatformArchitectureList(platformArchitectureAllowList);
				}

				if (InObject.TryGetStringArrayField("PlatformArchitectureDenyList", out string[]? platformArchitectureDenyList ))
				{
					module.PlatformArchitectureDenyList = ParsePlatformArchitectureList(platformArchitectureDenyList);
				}

				module.TargetAllowList = InObject.GetEnumArrayFieldWithDeprecatedFallback<TargetType>("TargetAllowList", "WhitelistTargets");
				module.TargetDenyList = InObject.GetEnumArrayFieldWithDeprecatedFallback<TargetType>("TargetDenyList", "BlacklistTargets");
				module.TargetConfigurationAllowList = InObject.GetEnumArrayFieldWithDeprecatedFallback<UnrealTargetConfiguration>("TargetConfigurationAllowList", "WhitelistTargetConfigurations");
				module.TargetConfigurationDenyList = InObject.GetEnumArrayFieldWithDeprecatedFallback<UnrealTargetConfiguration>("TargetConfigurationDenyList", "BlacklistTargetConfigurations");
			}
			catch (BuildException ex)
			{
				ExceptionUtils.AddContext(ex, "while parsing module descriptor '{0}'", module.Name);
				throw;
			}

			string[]? programAllowList;
			if (InObject.TryGetStringArrayFieldWithDeprecatedFallback("ProgramAllowList", "WhitelistPrograms", out programAllowList))
			{
				module.ProgramAllowList = programAllowList;
			}

			string[]? programDenyList;
			if (InObject.TryGetStringArrayFieldWithDeprecatedFallback("ProgramDenyList", "BlacklistPrograms", out programDenyList))
			{
				module.ProgramDenyList = programDenyList;
			}
			
			string[]? gameTargetAllowList;
			if (InObject.TryGetStringArrayField("GameTargetAllowList", out gameTargetAllowList))
			{
				module.GameTargetAllowList = gameTargetAllowList;
			}

			string[]? gameTargetDenyList;
			if (InObject.TryGetStringArrayField("GameTargetDenyList", out gameTargetDenyList))
			{
				module.GameTargetDenyList = gameTargetDenyList;
			}
			
			string[]? additionalDependencies;
			if (InObject.TryGetStringArrayField("AdditionalDependencies", out additionalDependencies))
			{
				module.AdditionalDependencies = additionalDependencies;
			}

			bool hasExplicitPlatforms;
			if (InObject.TryGetBoolField("HasExplicitPlatforms", out hasExplicitPlatforms))
			{
				module.bHasExplicitPlatforms = hasExplicitPlatforms;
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
			if (bHasExplicitPlatforms)
			{
				writer.WriteValue("HasExplicitPlatforms", bHasExplicitPlatforms);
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
			if (bHasExplicitPlatforms)
			{
				moduleObject.AddOrSetFieldValue("HasExplicitPlatforms", bHasExplicitPlatforms);
			}
			return moduleObject;
		}

		/// <summary>
		/// Write an array of module descriptors
		/// </summary>
		/// <param name="Writer">The Json writer to output to</param>
		/// <param name="Name">Name of the array</param>
		/// <param name="Modules">Array of modules</param>
		public static void WriteArray(JsonWriter Writer, string Name, ModuleDescriptor[]? Modules)
		{
			if (Modules != null && Modules.Length > 0)
			{
				Writer.WriteArrayStart(Name);
				foreach (ModuleDescriptor module in Modules)
				{
					module.Write(Writer);
				}
				Writer.WriteArrayEnd();
			}
		}

		/// <summary>
		/// Updates a JsonObject with an array of module descriptors 
		/// </summary>
		/// <param name="InObject">The JsonObject to update.</param>
		/// <param name="Name">Name of the array</param>
		/// <param name="Modules">Array of modules</param>
		public static void UpdateJson(JsonObject InObject, string Name, ModuleDescriptor[]? Modules)
		{
			if (Modules != null && Modules.Length > 0)
			{
				JsonObject[] jsonObjects = [.. Modules.Select(x => x.ToJsonObject())];
				InObject.AddOrSetFieldValue(Name, jsonObjects);
			}
		}

		/// <summary>
		/// Produces any warnings and errors for the module settings
		/// </summary>
		/// <param name="File">File containing the module declaration</param>
		public void Validate(FileReference File)
		{
			if (Type == ModuleHostType.Developer)
			{
				Log.TraceWarningOnce("The 'Developer' module type has been deprecated in 4.24. Use 'DeveloperTool' for modules that can be loaded by game/client/server targets in non-shipping configurations, or 'UncookedOnly' for modules that should only be loaded by uncooked editor and program targets (eg. modules containing blueprint nodes)");
				Log.TraceWarningOnce(File, "The 'Developer' module type has been deprecated in 4.24.");
			}
		}

		/// <summary>
		/// Determines whether the given plugin module is part of the current build.
		/// </summary>
		/// <param name="Platform">The platform being compiled for</param>
		/// <param name="Configuration">The target configuration being compiled for</param>
		/// <param name="TargetName">Name of the target being built</param>
		/// <param name="TargetType">The type of the target being compiled</param>
		/// <param name="bBuildDeveloperTools">Whether the configuration includes developer tools (typically UEBuildConfiguration.bBuildDeveloperTools for UBT callers)</param>
		/// <param name="bBuildRequiresCookedData">Whether the configuration requires cooked content (typically UEBuildConfiguration.bBuildRequiresCookedData for UBT callers)</param>
		/// <param name="Architectures">The architectures being compiled</param>
		public bool IsCompiledInConfiguration(UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration, string TargetName, TargetType TargetType, bool bBuildDeveloperTools, bool bBuildRequiresCookedData, UnrealArchitectures? Architectures = null)
		{
			return IsCompiledInConfiguration(Platform, Configuration, TargetName, TargetType, bBuildDeveloperTools, bBuildRequiresCookedData, Architectures, out string? _);
		}

		/// <summary>
		/// Determines whether the given plugin module is part of the current build.
		/// </summary>
		/// <param name="Platform">The platform being compiled for</param>
		/// <param name="Configuration">The target configuration being compiled for</param>
		/// <param name="TargetName">Name of the target being built</param>
		/// <param name="TargetType">The type of the target being compiled</param>
		/// <param name="bBuildDeveloperTools">Whether the configuration includes developer tools (typically UEBuildConfiguration.bBuildDeveloperTools for UBT callers)</param>
		/// <param name="bBuildRequiresCookedData">Whether the configuration requires cooked content (typically UEBuildConfiguration.bBuildRequiresCookedData for UBT callers)</param>
		/// <param name="Architectures">The architectures being compiled</param>
		/// <param name="invalidReason">Out parameter, reason why this plugin module is invalid</param>
		public bool IsCompiledInConfiguration(UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration, string TargetName, TargetType TargetType, bool bBuildDeveloperTools, bool bBuildRequiresCookedData, UnrealArchitectures? Architectures, [NotNullWhen(false)] out string? invalidReason)
		{
			// Check the platform is allowed
			// important note: we don't check the length of the platform allow list, because if an unknown platform was read in, but was not valid, the 
			// list will exist but be empty. In this case, we need to disallow all platforms from building, otherwise, build errors will occur when
			// it starts compiling for _all_ platforms. This means we don't need to check bHasExplicitPlatforms either

			if (PlatformAllowList != null && !PlatformAllowList.Contains(Platform))
			{
				invalidReason = $"PlatformAllowList does not include {Platform}";
				return false;
			}

			// Check the platform is not denied
			if (PlatformDenyList != null && PlatformDenyList.Contains(Platform))
			{
				invalidReason = $"PlatformDenyList includes {Platform}";
				return false;
			}

			// Check the architecture is allowed
			if (Architectures != null && !Architectures.bIsMultiArch && PlatformArchitectureAllowList != null && PlatformArchitectureAllowList.TryGetValue(Platform, out List<UnrealArch>? allowedArchitectures) && !allowedArchitectures.Contains(Architectures.SingleArchitecture))
			{
				invalidReason = $"PlatformArchitectureAllowList does not include {Platform}:{Architectures.SingleArchitecture}";
				return false;
			}

			// check the architecture is not denied
			if (Architectures != null && Architectures.bIsMultiArch && PlatformArchitectureDenyList != null && PlatformArchitectureDenyList.ContainsKey(Platform))
			{
				throw new Exception($"PlatformArchitectureDenyList does not support {Platform} Multi-architecture builds ({Name})");
			}
			if (Architectures != null && !Architectures.bIsMultiArch && PlatformArchitectureDenyList != null && PlatformArchitectureDenyList.TryGetValue(Platform, out List<UnrealArch>? deniedArchitectures) && deniedArchitectures.Contains(Architectures.SingleArchitecture))
			{
				invalidReason = $"PlatformArchitectureDenyList includes {Platform}:{Architectures.SingleArchitecture}";
				return false;
			}

			// Check the target is allowed
			if (TargetAllowList != null && TargetAllowList.Length > 0 && !TargetAllowList.Contains(TargetType))
			{
				invalidReason = $"TargetAllowList does not include {TargetType}";
				return false;
			}

			// Check the target is not denied
			if (TargetDenyList != null && TargetDenyList.Contains(TargetType))
			{
				invalidReason = $"PlatformDenyList includes {TargetType}";
				return false;
			}

			// Check the target configuration is allowed
			if (TargetConfigurationAllowList != null && TargetConfigurationAllowList.Length > 0 && !TargetConfigurationAllowList.Contains(Configuration))
			{
				invalidReason = $"TargetConfigurationAllowList does not include {Configuration}";
				return false;
			}

			// Check the target configuration is not denied
			if (TargetConfigurationDenyList != null && TargetConfigurationDenyList.Contains(Configuration))
			{
				invalidReason = $"TargetConfigurationDenyList includes {Configuration}";
				return false;
			}

			if (TargetType == TargetType.Program)
			{
				// Check the program name is on the allow list. Note that this behavior is slightly different to other allow/deny checks; we will allow a module of any type if it's explicitly allowed for this program.
				if (ProgramAllowList != null && ProgramAllowList.Length > 0)
				{
					if (!ProgramAllowList.Contains(TargetName))
					{
						invalidReason = $"ProgramAllowList does not include {TargetName}";
						return false;
					}
					invalidReason = null;
					return true;
				}

				// Check the program name is not denied
				if (ProgramDenyList != null && ProgramDenyList.Contains(TargetName))
				{
					invalidReason = $"ProgramDenyList includes {TargetName}";
					return false;
				}
			}
			else 
			{
				// Check that the TargetName is allowed
				if (GameTargetAllowList != null && GameTargetAllowList.Length > 0 && !GameTargetAllowList.Contains(TargetName))
				{
					invalidReason = $"GameTargetAllowList does not include {TargetName}";
					return false;
				}
				
				// Check that the TargetName is not denied
				if (GameTargetDenyList != null && GameTargetDenyList.Contains(TargetName))
				{
					invalidReason = $"GameTargetDenyList includes {TargetName}";
					return false;
				}
			}

			// Check the module is compatible with this target.
			invalidReason = $"Module Type {Type} not supported for Target Type {TargetType}";
			switch (Type)
			{
				case ModuleHostType.Runtime:
				case ModuleHostType.RuntimeNoCommandlet:
					return TargetType != TargetType.Program;
				case ModuleHostType.RuntimeAndProgram:
					return true;
				case ModuleHostType.CookedOnly:
					return bBuildRequiresCookedData;
				case ModuleHostType.UncookedOnly:
					return !bBuildRequiresCookedData;
				case ModuleHostType.Developer:
					return TargetType == TargetType.Editor || TargetType == TargetType.Program;
				case ModuleHostType.DeveloperTool:
					return bBuildDeveloperTools;
				case ModuleHostType.Editor:
				case ModuleHostType.EditorNoCommandlet:
					return TargetType == TargetType.Editor;
				case ModuleHostType.EditorAndProgram:
					return TargetType == TargetType.Editor || TargetType == TargetType.Program;
				case ModuleHostType.Program:
					return TargetType == TargetType.Program;
				case ModuleHostType.ServerOnly:
					return TargetType != TargetType.Program && TargetType != TargetType.Client;
				case ModuleHostType.ClientOnly:
				case ModuleHostType.ClientOnlyNoCommandlet:
					return TargetType != TargetType.Program && TargetType != TargetType.Server;
			}

			return false;
		}
	}
}
