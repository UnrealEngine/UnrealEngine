// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics.CodeAnalysis;
using System.Text.Json;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// The version format for .uplugin files. This rarely changes now; plugin descriptors should maintain backwards compatibility automatically.
	/// </summary>
#pragma warning disable CA1027 // Mark enums with FlagsAttribute
	public enum PluginDescriptorVersion
#pragma warning restore CA1027 // Mark enums with FlagsAttribute
	{
		/// <summary>
		/// Invalid
		/// </summary>
		Invalid = 0,

		/// <summary>
		/// Initial version
		/// </summary>
		Initial = 1,

		/// <summary>
		/// Adding SampleNameHash
		/// </summary>
		NameHash = 2,

		/// <summary>
		/// Unifying plugin/project files (since abandoned, but backwards compatibility maintained)
		/// </summary>
		ProjectPluginUnification = 3,

		/// <summary>
		/// This needs to be the last line, so we can calculate the value of Latest below
		/// </summary>
		LatestPlusOne,

#pragma warning disable CA1069 // Enums should not have duplicate values - having access to Latest is useful
		/// <summary>
		/// The latest plugin descriptor version
		/// </summary>
		Latest = LatestPlusOne - 1
#pragma warning restore CA1069
	}

	/// <summary>
	/// In-memory representation of a .uplugin file
	/// </summary>
	public class PluginDescriptor
	{
		/// <summary>
		/// Descriptor version number
		/// </summary>
		public int FileVersion;

		/// <summary>
		/// Version number for the plugin.  The version number must increase with every version of the plugin, so that the system 
		/// can determine whether one version of a plugin is newer than another, or to enforce other requirements.  This version
		/// number is not displayed in front-facing UI.  Use the VersionName for that.
		/// </summary>
		public int Version;

		/// <summary>
		/// Name of the version for this plugin.  This is the front-facing part of the version number.  It doesn't need to match
		/// the version number numerically, but should be updated when the version number is increased accordingly.
		/// </summary>
		public string? VersionName;

		/// <summary>
		/// Friendly name of the plugin
		/// </summary>
		public string? FriendlyName;

		/// <summary>
		/// Description of the plugin
		/// </summary>
		public string? Description;

		/// <summary>
		/// The name of the category this plugin
		/// </summary>
		public string? Category;

		/// <summary>
		/// The company or individual who created this plugin.  This is an optional field that may be displayed in the user interface.
		/// </summary>
		public string? CreatedBy;

		/// <summary>
		/// Hyperlink URL string for the company or individual who created this plugin.  This is optional.
		/// </summary>
		public string? CreatedByURL;

		/// <summary>
		/// Documentation URL string.
		/// </summary>
		public string? DocsURL;

		/// <summary>
		/// Marketplace URL for this plugin. This URL will be embedded into projects that enable this plugin, so we can redirect to the marketplace if a user doesn't have it installed.
		/// </summary>
		public string? MarketplaceURL;

		/// <summary>
		/// Support URL/email for this plugin.
		/// </summary>
		public string? SupportURL;

		/// <summary>
		/// Sets the version of the engine that this plugin is compatible with.
		/// </summary>
		public string? EngineVersion;
		
		/// <summary>
		/// Sets the version of the engine at which this plugin has been deprecated.
		/// </summary>
		public string? DeprecatedEngineVersion;

		/// <summary>
		/// If true, this plugin from a platform extension extending another plugin */
		/// </summary>
		public bool bIsPluginExtension;

		/// <summary>
		/// List of platforms supported by this plugin. This list will be copied to any plugin reference from a project file, to allow filtering entire plugins from staged builds.
		/// </summary>
		public List<UnrealTargetPlatform>? SupportedTargetPlatforms;

		/// <summary>
		/// List of programs supported by this plugin.
		/// </summary>
		public string[]? SupportedPrograms;

		/// <summary>
		/// List of all modules associated with this plugin
		/// </summary>
		public List<ModuleDescriptor>? Modules;

		/// <summary>
		/// List of all localization targets associated with this plugin
		/// </summary>
		public LocalizationTargetDescriptor[]? LocalizationTargets;

		/// <summary>
		/// The Verse path to the root of this plugin's content directory
		/// </summary>
		public string? VersePath;

		/// <summary>
		/// Origin/visibility of Verse code in this plugin's Content/Verse folder
		/// </summary>
		public VerseScope VerseScope = VerseScope.PublicUser;

		/// <summary>
		/// The version of the Verse language that this plugin targets.
		/// If no value is specified, the latest stable version is used.
		/// </summary>
		public uint? VerseVersion;

		/// <summary>
		/// Whether to generate Verse source code definitions from assets contained in this plugin
		/// </summary>
		public bool? bEnableVerseAssetReflection = false;

		/// <summary>
		/// Whether this plugin has SceneGraph enabled, which impacts the generated Verse Asset Digest.
		/// </summary>
		public bool? bEnableSceneGraph = false;

		/// <summary>
		/// Whether this plugin has SceneGraph Animation enabled, which impacts the generated Verse Asset Digest.
		/// </summary>
		public bool? bEnableSceneGraphAnimation = false;

		/// <summary>
		/// Whether to include asset redirectors in the generated Verse Asset Digest.
		/// </summary>
		public bool? bEnableVerseAssetRedirectorReflection = false;

		/// <summary>
		/// Default accessibility of Verse modules created by asset reflection.
		/// </summary>
		public VerseAssetAccessSpecifier DefaultVerseAssetAccessSpecifier = VerseAssetAccessSpecifier.Private;

		/// <summary>
		/// Whether this plugin should be enabled by default for all projects
		/// </summary>
		public Nullable<bool> bEnabledByDefault;

		/// <summary>
		/// Can this plugin contain content?
		/// </summary>
		public bool bCanContainContent;

		/// <summary>
		/// Can this plugin contain Verse code (either in content directory or in any of its modules)?
		/// </summary>
		public bool bCanContainVerse;

		/// <summary>
		/// Marks the plugin as beta in the UI
		/// </summary>
		public bool bIsBetaVersion;

		/// <summary>
		/// Marks the plugin as experimental in the UI
		/// </summary>
		public bool bIsExperimentalVersion;

		/// <summary>
		/// Set for plugins which are installed
		/// </summary>
		public bool bInstalled;

		/// <summary>
		/// For plugins that are under a platform folder (eg. /IOS/), determines whether compiling the plugin requires the build platform and/or SDK to be available
		/// </summary>
		public bool bRequiresBuildPlatform;

		/// <summary>
		/// When true, prevents other plugins from depending on this plugin
		/// </summary>
		public bool bIsSealed;

		/// <summary>
		/// When true, this plugin should not contain any code or modules.
		/// </summary>
		public bool bNoCode;

		/// <summary>
		/// When true, link all plugin modules into one binary in modular builds.
		/// Ignored in a platform extension, which only contributes SupportedTargetPlatforms and Modules to its parent.
		/// </summary>
		public bool bMergeModules;

		/// <summary>
		/// If true, the GameFeaturePlugin this is on should have no content other than the GameFeatureData asset.
		/// </summary>
		public bool bNoGameFeatureContent;

		/// <summary>
		/// When true, this plugin's modules will not be loaded automatically nor will it's content be mounted automatically. It will load/mount when explicitly requested and LoadingPhases will be ignored
		/// </summary>
		public bool bExplicitlyLoaded;

		/// <summary>
		/// Marks this plugin as a test plugin. Compiled by targets that set bEnableAllTestPlugins, except Program builds. Keeping its code out of Shipping is the plugin's own concern (module Type or a compile guard).
		/// </summary>
		public bool bTestPlugin;

		/// <summary>
		/// When true, an empty SupportedTargetPlatforms is interpreted as 'no platforms' with the expectation that explicit platforms will be added in plugin platform extensions
		/// </summary>
		public bool bHasExplicitPlatforms;

		/// <summary>
		/// Set of pre-clean steps to execute, keyed by host platform name.
		/// </summary>
		public CustomBuildSteps? PreCleanSteps;

		/// <summary>
		/// Set of post-clean steps to execute, keyed by host platform name.
		/// </summary>
		public CustomBuildSteps? PostCleanSteps;

		/// <summary>
		/// Set of pre-build steps to execute, keyed by host platform name.
		/// </summary>
		public CustomBuildSteps? PreBuildSteps;

		/// <summary>
		/// Set of post-build steps to execute, keyed by host platform name.
		/// </summary>
		public CustomBuildSteps? PostBuildSteps;

		/// <summary>
		/// Additional plugins that this plugin depends on
		/// </summary>
		public List<PluginReferenceDescriptor>? Plugins;

		/// <summary>
		/// Plugins that this plugin should never depend on
		/// </summary>
		public string[]? DisallowedPlugins;

		/// <summary>
		/// The JsonObject created from reading a .uplugin on disk or from parsing a json text
		/// This preserves the order of all the fields from the source json as well as account for any custom fields.
		/// </summary>
		private readonly JsonObject _cachedJson;

		/// <summary>
		/// Read-only access to the raw JSON object for this plugin descriptor.
		/// Callers can use this to read non-standard fields that are not modelled by this class.
		/// </summary>
		public JsonObject RawJson => _cachedJson;

		/// <summary>
		/// Reads a plugin descriptor from a json object
		/// </summary>
		/// <param name="RawObject">The object to read from</param>
		/// <param name="PluginPath"></param>
		/// <returns>New plugin descriptor</returns>
		public PluginDescriptor(JsonObject RawObject, FileReference PluginPath)
		{
			_cachedJson = RawObject;
			// Read the version
			if (!RawObject.TryGetIntegerField("FileVersion", out FileVersion))
			{
				if (!RawObject.TryGetIntegerField("PluginFileVersion", out FileVersion))
				{
					throw new BuildException("Plugin descriptor does not contain a valid FileVersion entry");
				}
			}

			// Check it's not newer than the latest version we can parse
			if (FileVersion > (int)PluginDescriptorVersion.Latest)
			{
				throw new BuildException("Plugin descriptor appears to be in a newer version ({0}) of the file format that we can load (max version: {1}).", FileVersion, (int)PluginDescriptorVersion.Latest);
			}

			// Read the other fields
			RawObject.TryGetIntegerField("Version", out Version);
			RawObject.TryGetStringField("VersionName", out VersionName);
			RawObject.TryGetStringField("FriendlyName", out FriendlyName);
			RawObject.TryGetStringField("Description", out Description);

			if (!RawObject.TryGetStringField("Category", out Category))
			{
				// Category used to be called CategoryPath in .uplugin files
				RawObject.TryGetStringField("CategoryPath", out Category);
			}

			// Due to a difference in command line parsing between Windows and Mac, we shipped a few Mac samples containing
			// a category name with escaped quotes. Remove them here to make sure we can list them in the right category.
			if (Category != null && Category.Length >= 2 && Category.StartsWith("\"", StringComparison.Ordinal) && Category.EndsWith("\"", StringComparison.Ordinal))
			{
				Category = Category.Substring(1, Category.Length - 2);
			}

			RawObject.TryGetStringField("CreatedBy", out CreatedBy);
			RawObject.TryGetStringField("CreatedByURL", out CreatedByURL);
			RawObject.TryGetStringField("DocsURL", out DocsURL);
			RawObject.TryGetStringField("MarketplaceURL", out MarketplaceURL);
			RawObject.TryGetStringField("SupportURL", out SupportURL);
			RawObject.TryGetStringField("EngineVersion", out EngineVersion);
			RawObject.TryGetStringField("DeprecatedEngineVersion", out DeprecatedEngineVersion);
			RawObject.TryGetStringArrayField("SupportedPrograms", out SupportedPrograms);
			RawObject.TryGetBoolField("bIsPluginExtension", out bIsPluginExtension);

			string[]? supportedTargetPlatformNames;
			if (RawObject.TryGetStringArrayField("SupportedTargetPlatforms", out supportedTargetPlatformNames))
			{
				SupportedTargetPlatforms = [];
				foreach (string targetPlatformName in supportedTargetPlatformNames)
				{
					UnrealTargetPlatform platform;
					if (UnrealTargetPlatform.TryParse(targetPlatformName, out platform))
					{
						SupportedTargetPlatforms.Add(platform);
					}
					else if ( !IsAllowableMissingPlatform(targetPlatformName, PluginPath.Directory) )
					{
						Log.TraceWarningTask(PluginPath, $"Unknown platform {targetPlatformName} listed in plugin with FriendlyName \"{FriendlyName}\"");
					}
				}
			}

			JsonObject[]? modulesArray;
			if (RawObject.TryGetObjectArrayField("Modules", out modulesArray))
			{
				Modules = [.. Array.ConvertAll(modulesArray, x => ModuleDescriptor.FromJsonObject(x, PluginPath))];
			}

			JsonObject[]? localizationTargetsArray;
			if (RawObject.TryGetObjectArrayField("LocalizationTargets", out localizationTargetsArray))
			{
				LocalizationTargets = Array.ConvertAll(localizationTargetsArray, x => LocalizationTargetDescriptor.FromJsonObject(x));
			}

			RawObject.TryGetStringField("VersePath", out VersePath);

			VerseScope pluginVerseScope;
			if (RawObject.TryGetEnumField<VerseScope>("VerseScope", out pluginVerseScope))
			{
				VerseScope = pluginVerseScope;
			}

			uint pluginVerseVersion;
			if (RawObject.TryGetUnsignedIntegerField("VerseVersion", out pluginVerseVersion))
			{
				VerseVersion = pluginVerseVersion;
			}

			bool bPluginEnableVerseAssetReflection;
			if (RawObject.TryGetBoolField("EnableVerseAssetReflection", out bPluginEnableVerseAssetReflection))
			{
				bEnableVerseAssetReflection = bPluginEnableVerseAssetReflection;
			}

			bool bPluginEnableSceneGraph;
			if (RawObject.TryGetBoolField("EnableSceneGraph", out bPluginEnableSceneGraph))
			{
				bEnableSceneGraph = bPluginEnableSceneGraph;
			}

			bool bPluginEnableSceneGraphAnimation;
			if (RawObject.TryGetBoolField("EnableSceneGraphAnimation", out bPluginEnableSceneGraphAnimation))
			{
				bEnableSceneGraphAnimation = bPluginEnableSceneGraphAnimation;
			}

			bool bPluginEnableVerseAssetRedirectorReflection;
			if (RawObject.TryGetBoolField("EnableVerseAssetRedirectorReflection", out bPluginEnableVerseAssetRedirectorReflection))
			{
				bEnableVerseAssetRedirectorReflection = bPluginEnableVerseAssetRedirectorReflection;
			}

			VerseAssetAccessSpecifier pluginAssetAccessSpecifier;
			if (RawObject.TryGetEnumField<VerseAssetAccessSpecifier>("DefaultVerseAssetAccessSpecifier", out pluginAssetAccessSpecifier))
			{
				DefaultVerseAssetAccessSpecifier = pluginAssetAccessSpecifier;
			}

			bool bEnabledByDefaultValue;
			if (RawObject.TryGetBoolField("EnabledByDefault", out bEnabledByDefaultValue))
			{
				bEnabledByDefault = bEnabledByDefaultValue;
			}

			RawObject.TryGetBoolField("CanContainContent", out bCanContainContent);
			RawObject.TryGetBoolField("CanContainVerse", out bCanContainVerse);
			RawObject.TryGetBoolField("IsBetaVersion", out bIsBetaVersion);
			RawObject.TryGetBoolField("IsExperimentalVersion", out bIsExperimentalVersion);
			RawObject.TryGetBoolField("Installed", out bInstalled);

			bool bCanBeUsedWithUnrealHeaderTool;
			if (RawObject.TryGetBoolField("CanBeUsedWithUnrealHeaderTool", out bCanBeUsedWithUnrealHeaderTool) && bCanBeUsedWithUnrealHeaderTool)
			{
				Array.Resize(ref SupportedPrograms, (SupportedPrograms == null) ? 1 : SupportedPrograms.Length + 1);
				SupportedPrograms[^1] = "UnrealHeaderTool";
			}

			RawObject.TryGetBoolField("RequiresBuildPlatform", out bRequiresBuildPlatform);
			RawObject.TryGetBoolField("Sealed", out bIsSealed);
			RawObject.TryGetBoolField("NoCode", out bNoCode);
			RawObject.TryGetBoolField("MergeModules", out bMergeModules);
			RawObject.TryGetBoolField("NoGameFeatureContent", out bNoGameFeatureContent);
			RawObject.TryGetBoolField("ExplicitlyLoaded", out bExplicitlyLoaded);
			RawObject.TryGetBoolField("TestPlugin", out bTestPlugin);
			RawObject.TryGetBoolField("HasExplicitPlatforms", out bHasExplicitPlatforms);

			CustomBuildSteps.TryRead(RawObject, "PreCleanSteps", out PreCleanSteps);
			CustomBuildSteps.TryRead(RawObject, "PostCleanSteps", out PostCleanSteps);
			CustomBuildSteps.TryRead(RawObject, "PreBuildSteps", out PreBuildSteps);
			CustomBuildSteps.TryRead(RawObject, "PostBuildSteps", out PostBuildSteps);

			JsonObject[]? pluginsArray;
			if (RawObject.TryGetObjectArrayField("Plugins", out pluginsArray))
			{
				Plugins = [.. Array.ConvertAll(pluginsArray, x => PluginReferenceDescriptor.FromJsonObject(x))];
			}

			JsonObject[]? disallowedPluginsArray;
			if (RawObject.TryGetObjectArrayField("DisallowedPlugins", out disallowedPluginsArray))
			{
				DisallowedPlugins = Array.ConvertAll(disallowedPluginsArray, x => x.GetStringField("Name"));
			}
			else
			{
				// Backwards compatibility still check for a simple array.
				RawObject.TryGetStringArrayField("DisallowedPlugins", out DisallowedPlugins);
			}
		}

		/// <summary>
		/// Creates a plugin descriptor from a file on disk preserving all custom fields in the file.
		/// </summary>
		/// <param name="FileName">The filename to read</param>
		/// <returns>New plugin descriptor</returns>
		public static PluginDescriptor FromFile(FileReference FileName)
		{
			try
			{
				JsonObject rawObject = JsonObject.Read(FileName);

				PluginDescriptor descriptor = new(rawObject, FileName);
				descriptor.Validate(FileName);
				return descriptor;
			}
			catch (JsonException ex)
			{
				throw new JsonException($"{ex.Message} (in {FileName})", FileName.FullName, ex.LineNumber, ex.BytePositionInLine, ex);
			}
		}

		/// <summary>
		/// Saves the descriptor to disk. This only saves the default fields in a .uplugin and does not account for cusotm fields.
		/// </summary>
		/// <param name="FileName">The filename to write to</param>
		public void Save(string FileName)
		{
			using (JsonWriter writer = new(FileName))
			{
				writer.WriteObjectStart();
				Write(writer);
				writer.WriteObjectEnd();
			}
		}

		/// <summary>
		/// Saves the descriptor to disk preserving all custom fields that were read in.
		/// </summary>
		/// <param name="fileName">The filename to write to</param>
		public void Save2(string fileName)
		{
			// @TODO: This should replace all instances of Save() at some point in the future. There's just still a lot of references to test and refactor that needs to be verified. 
			UpdateJson();
			string jsonString = _cachedJson.ToJsonString();
			File.WriteAllText(fileName, jsonString);
		}

		/// <summary>
		/// Writes the plugin descriptor to an existing Json writer
		/// </summary>
		/// <param name="Writer">The writer to receive plugin data</param>
		public void Write(JsonWriter Writer)
		{
			Writer.WriteValue("FileVersion", (int)ProjectDescriptorVersion.Latest);
			Writer.WriteValue("Version", Version);
			Writer.WriteValue("VersionName", VersionName);
			Writer.WriteValue("FriendlyName", FriendlyName);
			Writer.WriteValue("Description", Description);
			Writer.WriteValue("Category", Category);
			Writer.WriteValue("CreatedBy", CreatedBy);
			Writer.WriteValue("CreatedByURL", CreatedByURL);
			Writer.WriteValue("DocsURL", DocsURL);
			Writer.WriteValue("MarketplaceURL", MarketplaceURL);
			Writer.WriteValue("SupportURL", SupportURL);
			if (!String.IsNullOrEmpty(EngineVersion))
			{
				Writer.WriteValue("EngineVersion", EngineVersion);
			}
			if (!String.IsNullOrEmpty(DeprecatedEngineVersion))
			{
				Writer.WriteValue("DeprecatedEngineVersion", DeprecatedEngineVersion);
			}
			if (!String.IsNullOrEmpty(VersePath))
			{
				Writer.WriteValue("VersePath", VersePath);
			}
			if (VerseScope != VerseScope.PublicUser)
			{
				Writer.WriteValue("VerseScope", VerseScope.ToString());
			}
			if (VerseVersion.HasValue)
			{
				Writer.WriteValue("VerseVersion", VerseVersion.Value);
			}
			if (bEnableSceneGraph == true)
			{
				Writer.WriteValue("EnableSceneGraph", true);
			}
			if (bEnableSceneGraphAnimation == true)
			{
				Writer.WriteValue("EnableSceneGraphAnimation", true);
			}
			if (bEnableVerseAssetReflection == true)
			{
				Writer.WriteValue("EnableVerseAssetReflection", true);
			}
			if (bEnabledByDefault.HasValue)
			{
				Writer.WriteValue("EnabledByDefault", bEnabledByDefault.Value);
			}
			Writer.WriteValue("CanContainContent", bCanContainContent);
			if (bCanContainVerse)
			{
				Writer.WriteValue("CanContainVerse", bCanContainVerse);
			}
			if (bIsBetaVersion)
			{
				Writer.WriteValue("IsBetaVersion", bIsBetaVersion);
			}
			if (bIsExperimentalVersion)
			{
				Writer.WriteValue("IsExperimentalVersion", bIsExperimentalVersion);
			}
			if (bInstalled)
			{
				Writer.WriteValue("Installed", bInstalled);
			}

			if (bRequiresBuildPlatform)
			{
				Writer.WriteValue("RequiresBuildPlatform", bRequiresBuildPlatform);
			}

			if (bIsSealed)
			{
				Writer.WriteValue("Sealed", bIsSealed);
			}

			if (bNoCode)
			{
				Writer.WriteValue("NoCode", bNoCode);
			}

			if (bMergeModules)
			{
				Writer.WriteValue("MergeModules", bMergeModules);
			}

			if (bNoGameFeatureContent)
			{
				Writer.WriteValue("NoGameFeatureContent", bNoGameFeatureContent);
			}

			if (bExplicitlyLoaded)
			{
				Writer.WriteValue("ExplicitlyLoaded", bExplicitlyLoaded);
			}

			if (bTestPlugin)
			{
				Writer.WriteValue("TestPlugin", bTestPlugin);
			}

			if (bHasExplicitPlatforms)
			{
				Writer.WriteValue("HasExplicitPlatforms", bHasExplicitPlatforms);
			}

			if (SupportedTargetPlatforms != null && SupportedTargetPlatforms.Count > 0)
			{
				Writer.WriteStringArrayField("SupportedTargetPlatforms", [.. SupportedTargetPlatforms.Select<UnrealTargetPlatform, string>(x => x.ToString())]);
			}

			if (SupportedPrograms != null && SupportedPrograms.Length > 0)
			{
				Writer.WriteStringArrayField("SupportedPrograms", SupportedPrograms);
			}
			if (bIsPluginExtension)
			{
				Writer.WriteValue("bIsPluginExtension", bIsPluginExtension);
			}

			if (Modules != null && Modules.Count > 0)
			{
				ModuleDescriptor.WriteArray(Writer, "Modules", [.. Modules]);
			}

			LocalizationTargetDescriptor.WriteArray(Writer, "LocalizationTargets", LocalizationTargets);

			PreCleanSteps?.Write(Writer, "PreCleanSteps");

			PostCleanSteps?.Write(Writer, "PostCleanSteps");

			PreBuildSteps?.Write(Writer, "PreBuildSteps");

			PostBuildSteps?.Write(Writer, "PostBuildSteps");

			if (Plugins != null && Plugins.Count > 0)
			{
				PluginReferenceDescriptor.WriteArray(Writer, "Plugins", [.. Plugins]);
			}

			if (DisallowedPlugins != null && DisallowedPlugins.Length > 0)
			{
				Writer.WriteStringArrayField("DisallowedPlugins", DisallowedPlugins);
			}
		}

		private void UpdateJson()
		{
			_cachedJson.AddOrSetFieldValue("FileVersion", (int)ProjectDescriptorVersion.Latest);
			_cachedJson.AddOrSetFieldValue("Version", Version);
			_cachedJson.AddOrSetFieldValue("VersionName", VersionName);
			_cachedJson.AddOrSetFieldValue("FriendlyName", FriendlyName);
			_cachedJson.AddOrSetFieldValue("Description", Description);
			_cachedJson.AddOrSetFieldValue("Category", Category);
			_cachedJson.AddOrSetFieldValue("CreatedBy", CreatedBy);
			_cachedJson.AddOrSetFieldValue("CreatedByURL", CreatedByURL);
			_cachedJson.AddOrSetFieldValue("DocsURL", DocsURL);
			_cachedJson.AddOrSetFieldValue("MarketplaceURL", MarketplaceURL);
			_cachedJson.AddOrSetFieldValue("SupportURL", SupportURL);
			if (!String.IsNullOrEmpty(EngineVersion))
			{
				_cachedJson.AddOrSetFieldValue("EngineVersion", EngineVersion);
			}
			if (!String.IsNullOrEmpty(DeprecatedEngineVersion))
			{
				_cachedJson.AddOrSetFieldValue("DeprecatedEngineVersion", DeprecatedEngineVersion);
			}
			if (!String.IsNullOrEmpty(VersePath))
			{
				_cachedJson.AddOrSetFieldValue("VersePath", VersePath);
			}
			if (VerseScope != VerseScope.PublicUser)
			{
				_cachedJson.AddOrSetFieldValue("VerseScope", VerseScope.ToString());
			}
			if (bEnableSceneGraph == true)
			{
				_cachedJson.AddOrSetFieldValue("EnableSceneGraph", true);
			}
			if (bEnableSceneGraphAnimation == true)
			{
				_cachedJson.AddOrSetFieldValue("EnableSceneGraphAnimation", true);
			}
			if (bEnableVerseAssetReflection == true)
			{
				_cachedJson.AddOrSetFieldValue("EnableVerseAssetReflection", true);
			}
			if (bEnabledByDefault.HasValue)
			{
				_cachedJson.AddOrSetFieldValue("EnabledByDefault", bEnabledByDefault.Value);
			}
			_cachedJson.AddOrSetFieldValue("CanContainContent", bCanContainContent);
			if (bCanContainVerse)
			{
				_cachedJson.AddOrSetFieldValue("CanContainVerse", bCanContainVerse);
			}
			if (bIsBetaVersion)
			{
				_cachedJson.AddOrSetFieldValue("IsBetaVersion", bIsBetaVersion);
			}
			if (bIsExperimentalVersion)
			{
				_cachedJson.AddOrSetFieldValue("IsExperimentalVersion", bIsExperimentalVersion);
			}
			if (bInstalled)
			{
				_cachedJson.AddOrSetFieldValue("Installed", bInstalled);
			}

			if (bRequiresBuildPlatform)
			{
				_cachedJson.AddOrSetFieldValue("RequiresBuildPlatform", bRequiresBuildPlatform);
			}

			if (bIsSealed)
			{
				_cachedJson.AddOrSetFieldValue("Sealed", bIsSealed);
			}

			if (bMergeModules)
			{
				_cachedJson.AddOrSetFieldValue("MergeModules", bMergeModules);
			}
			else
			{
				_cachedJson.RemoveField("MergeModules");
			}

			if (bExplicitlyLoaded)
			{
				_cachedJson.AddOrSetFieldValue("ExplicitlyLoaded", bExplicitlyLoaded);
			}

			if (bTestPlugin)
			{
				_cachedJson.AddOrSetFieldValue("TestPlugin", bTestPlugin);
			}

			if (bHasExplicitPlatforms)
			{
				_cachedJson.AddOrSetFieldValue("HasExplicitPlatforms", bHasExplicitPlatforms);
			}

			if (SupportedTargetPlatforms != null && SupportedTargetPlatforms.Count > 0)
			{
				_cachedJson.AddOrSetFieldValue("SupportedTargetPlatforms", SupportedTargetPlatforms.Select<UnrealTargetPlatform, string>(x => x.ToString()).ToArray());
			}

			if (SupportedPrograms != null && SupportedPrograms.Length > 0)
			{
				_cachedJson.AddOrSetFieldValue("SupportedPrograms", SupportedPrograms);
			}
			if (bIsPluginExtension)
			{
				_cachedJson.AddOrSetFieldValue("bIsPluginExtension", bIsPluginExtension);
			}

			if (Modules != null && Modules.Count > 0)
			{
				ModuleDescriptor.UpdateJson(_cachedJson, "Modules", [.. Modules]);
			}

			LocalizationTargetDescriptor.UpdateJson(_cachedJson, "LocalizationTargets", LocalizationTargets);

			if (PreCleanSteps != null)
			{
				_cachedJson.AddOrSetFieldValue("PreCleanSteps", PreCleanSteps.ToJsonObject());
			}

			if (PostCleanSteps != null)
			{
				_cachedJson.AddOrSetFieldValue("PostCleanSteps", PostCleanSteps.ToJsonObject());
			}

			if (PreBuildSteps != null)
			{
				_cachedJson.AddOrSetFieldValue("PreBuildSteps", PreBuildSteps.ToJsonObject());
			}

			if (PostBuildSteps != null)
			{
				_cachedJson.AddOrSetFieldValue("PostBuildSteps", PostBuildSteps.ToJsonObject());
			}

			if (Plugins != null && Plugins.Count > 0)
			{
				PluginReferenceDescriptor.UpdateJson(_cachedJson, "Plugins", [.. Plugins]);
			}
			if (DisallowedPlugins != null && DisallowedPlugins.Length > 0)
			{
				_cachedJson.AddOrSetFieldValue("DisallowedPlugins", DisallowedPlugins);
			}
		}

		/// <summary>
		/// Produces any warnings and errors for the plugin descriptor
		/// </summary>
		/// <param name="FileName">File containing the plugin</param>
		public void Validate(FileReference FileName)
		{
			if (Modules != null)
			{
				foreach (ModuleDescriptor module in Modules)
				{
					module.Validate(FileName);
				}

				if (bIsPluginExtension)
				{
					foreach (ModuleDescriptor childModule in Modules)
					{
						if (childModule.bHasExplicitPlatforms && childModule.PlatformAllowList != null && childModule.PlatformAllowList.Count == 0)
						{
							// The order that child plugins are merged into the parent is undefined - there is no hierarchy. Only the PlatformAllowList and PlatformDenyList are currently merged into the parent
							// Having an explicity-empty list here suggests someone is trying to create a hierarchy and may get caught out if their module declaration also includes TargetAllowList, ProgramAllowList etc. as these properties will be ignored
							Log.TraceWarningOnce(FileName, $"Plugin extensions should not declare HasExplicitPlatforms with an empty PlatformAllowList. (module {childModule.Name})");
						}
					}
				}
			}
		}

		/// <summary>
		/// Determines if this reference enables the plugin for a given platform
		/// </summary>
		/// <param name="Platform">The platform to check</param>
		/// <returns>True if the plugin should be enabled</returns>
		public bool SupportsTargetPlatform(UnrealTargetPlatform Platform)
		{
			if (bHasExplicitPlatforms)
			{
				return SupportedTargetPlatforms != null && SupportedTargetPlatforms.Contains(Platform);
			}
			else
			{
				return SupportedTargetPlatforms == null || SupportedTargetPlatforms.Count == 0 || SupportedTargetPlatforms.Contains(Platform);
			}
		}

		/// <summary>
		/// Retrieve the list of supported target platforms as a string list
		/// </summary>
		/// <returns>String list of supported target platforms</returns>
		public string[]? GetSupportedTargetPlatformNames()
		{
			return SupportedTargetPlatforms?.Select(p => p.ToString()).ToArray();
		}

		/// <summary>
		/// Indicates whether it is acceptable for the given platform to be missing
		/// Typically for platform extensions that are not covered by NDA in third party plugins
		/// </summary>
		/// <param name="platform"></param>
		/// <param name="pluginFolder"></param>
		internal static bool IsAllowableMissingPlatform(string platform, DirectoryReference pluginFolder)
		{
			// certain directories should always show "best practice" and enforce plugin extensions
			DirectoryReference[] enforcedDirectories =
			[
				DirectoryReference.Combine(UnrealBuildBase.Unreal.EngineDirectory, "Plugins"),
				DirectoryReference.Combine(UnrealBuildBase.Unreal.RootDirectory, "Samples"),
			];
			if (enforcedDirectories.Any( x => pluginFolder.IsUnderDirectory(x) ) )
			{
				return false;
			}

			// all other plugin locations allow some unknown platforms (internal code, game projects etc)
			string[] allowedMissingPlatforms =
			[
				"WinGDK",
			];
			return allowedMissingPlatforms.Contains(platform);
		}

		/// <summary>
		/// Determines whether the given plugin module is part of the current build.
		/// </summary>
		/// <param name="Name">The name of the module</param>
		/// <param name="Platform">The platform being compiled for</param>
		/// <param name="Configuration">The target configuration being compiled for</param>
		/// <param name="TargetName">Name of the target being built</param>
		/// <param name="TargetType">The type of the target being compiled</param>
		/// <param name="bBuildDeveloperTools">Whether the configuration includes developer tools (typically UEBuildConfiguration.bBuildDeveloperTools for UBT callers)</param>
		/// <param name="bBuildRequiresCookedData">Whether the configuration requires cooked content (typically UEBuildConfiguration.bBuildRequiresCookedData for UBT callers)</param>
		/// <param name="Architectures">The architectures being built</param>
		/// <param name="invalidReason">Out parameter, reason why this plugin module is invalid</param>
		public bool IsModuleCompiledInConfiguration(string Name, UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration, string TargetName, TargetType TargetType, bool bBuildDeveloperTools, bool bBuildRequiresCookedData, UnrealArchitectures? Architectures, [NotNullWhen(false)] out string? invalidReason)
		{
			IEnumerable<ModuleDescriptor>? descriptors = Modules?.Where(x => x.Name == Name);
			if (descriptors == null)
			{
				invalidReason = null;
				return true;
			}

			HashSet<string> invalidReasons = [];

			foreach (ModuleDescriptor moduleInfo in descriptors)
			{
				if (!moduleInfo.IsCompiledInConfiguration(Platform, Configuration, TargetName, TargetType, bBuildDeveloperTools, bBuildRequiresCookedData, Architectures, out string? moduleInvalidReason))
				{
					invalidReasons.Add(moduleInvalidReason);
				}
				else
				{
					invalidReason = null;
					return true;
				}
			}

			invalidReason = invalidReasons.Any() ? String.Join(", ", invalidReasons.Order()) : null;
			return invalidReason == null;
		}
	}
}
