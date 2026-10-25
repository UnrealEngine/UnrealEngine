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
		public bool IsPluginExtension;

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
		public bool? EnableVerseAssetReflection = false;

		/// <summary>
		/// Whether this plugin has SceneGraph enabled, which impacts the generated Verse Asset Digest.
		/// </summary>
		public bool? EnableSceneGraph = false;

		/// <summary>
		/// Whether this plugin has SceneGraph Animation enabled, which impacts the generated Verse Asset Digest.
		/// </summary>
		public bool? EnableSceneGraphAnimation = false;

		/// <summary>
		/// Whether to include asset redirectors in the generated Verse Asset Digest.
		/// </summary>
		public bool? EnableVerseAssetRedirectorReflection = false;

		/// <summary>
		/// Default accessibility of Verse modules created by asset reflection.
		/// </summary>
		public VerseAssetAccessSpecifier DefaultVerseAssetAccessSpecifier = VerseAssetAccessSpecifier.Private;

		/// <summary>
		/// Whether this plugin should be enabled by default for all projects
		/// </summary>
		public Nullable<bool> EnabledByDefault;

		/// <summary>
		/// Can this plugin contain content?
		/// </summary>
		public bool CanContainContent;

		/// <summary>
		/// Can this plugin contain Verse code (either in content directory or in any of its modules)?
		/// </summary>
		public bool CanContainVerse;

		/// <summary>
		/// Marks the plugin as beta in the UI
		/// </summary>
		public bool IsBetaVersion;

		/// <summary>
		/// Marks the plugin as experimental in the UI
		/// </summary>
		public bool IsExperimentalVersion;

		/// <summary>
		/// Set for plugins which are installed
		/// </summary>
		public bool Installed;

		/// <summary>
		/// For plugins that are under a platform folder (eg. /IOS/), determines whether compiling the plugin requires the build platform and/or SDK to be available
		/// </summary>
		public bool RequiresBuildPlatform;

		/// <summary>
		/// When true, prevents other plugins from depending on this plugin
		/// </summary>
		public bool IsSealed;

		/// <summary>
		/// When true, this plugin should not contain any code or modules.
		/// </summary>
		public bool NoCode;

		/// <summary>
		/// When true, link all plugin modules into one binary in modular builds.
		/// Ignored in a platform extension, which only contributes SupportedTargetPlatforms and Modules to its parent.
		/// </summary>
		public bool MergeModules;

		/// <summary>
		/// If true, the GameFeaturePlugin this is on should have no content other than the GameFeatureData asset.
		/// </summary>
		public bool NoGameFeatureContent;

		/// <summary>
		/// When true, this plugin's modules will not be loaded automatically nor will it's content be mounted automatically. It will load/mount when explicitly requested and LoadingPhases will be ignored
		/// </summary>
		public bool ExplicitlyLoaded;

		/// <summary>
		/// Marks this plugin as a test plugin. Compiled by targets that set bEnableAllTestPlugins, except Program builds. Keeping its code out of Shipping is the plugin's own concern (module Type or a compile guard).
		/// </summary>
		public bool TestPlugin;

		/// <summary>
		/// When true, an empty SupportedTargetPlatforms is interpreted as 'no platforms' with the expectation that explicit platforms will be added in plugin platform extensions
		/// </summary>
		public bool HasExplicitPlatforms;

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
		/// <param name="rawObject">The object to read from</param>
		/// <param name="pluginPath"></param>
		/// <returns>New plugin descriptor</returns>
		public PluginDescriptor(JsonObject rawObject, FileReference pluginPath)
		{
			_cachedJson = rawObject;
			// Read the version
			if (!rawObject.TryGetIntegerField("FileVersion", out FileVersion))
			{
				if (!rawObject.TryGetIntegerField("PluginFileVersion", out FileVersion))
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
			rawObject.TryGetIntegerField("Version", out Version);
			rawObject.TryGetStringField("VersionName", out VersionName);
			rawObject.TryGetStringField("FriendlyName", out FriendlyName);
			rawObject.TryGetStringField("Description", out Description);

			if (!rawObject.TryGetStringField("Category", out Category))
			{
				// Category used to be called CategoryPath in .uplugin files
				rawObject.TryGetStringField("CategoryPath", out Category);
			}

			// Due to a difference in command line parsing between Windows and Mac, we shipped a few Mac samples containing
			// a category name with escaped quotes. Remove them here to make sure we can list them in the right category.
			if (Category != null && Category.Length >= 2 && Category.StartsWith('"') && Category.EndsWith('"'))
			{
				Category = Category.Substring(1, Category.Length - 2);
			}

			rawObject.TryGetStringField("CreatedBy", out CreatedBy);
			rawObject.TryGetStringField("CreatedByURL", out CreatedByURL);
			rawObject.TryGetStringField("DocsURL", out DocsURL);
			rawObject.TryGetStringField("MarketplaceURL", out MarketplaceURL);
			rawObject.TryGetStringField("SupportURL", out SupportURL);
			rawObject.TryGetStringField("EngineVersion", out EngineVersion);
			rawObject.TryGetStringField("DeprecatedEngineVersion", out DeprecatedEngineVersion);
			rawObject.TryGetStringArrayField("SupportedPrograms", out SupportedPrograms);
			rawObject.TryGetBoolField("bIsPluginExtension", out IsPluginExtension);

			string[]? supportedTargetPlatformNames;
			if (rawObject.TryGetStringArrayField("SupportedTargetPlatforms", out supportedTargetPlatformNames))
			{
				SupportedTargetPlatforms = [];
				foreach (string targetPlatformName in supportedTargetPlatformNames)
				{
					UnrealTargetPlatform platform;
					if (UnrealTargetPlatform.TryParse(targetPlatformName, out platform))
					{
						SupportedTargetPlatforms.Add(platform);
					}
					else if ( !IsAllowableMissingPlatform(targetPlatformName, pluginPath.Directory) )
					{
						Log.TraceWarningTask(pluginPath, $"Unknown platform {targetPlatformName} listed in plugin with FriendlyName \"{FriendlyName}\"");
					}
				}
			}

			JsonObject[]? modulesArray;
			if (rawObject.TryGetObjectArrayField("Modules", out modulesArray))
			{
				Modules = [.. Array.ConvertAll(modulesArray, x => ModuleDescriptor.FromJsonObject(x, pluginPath))];
			}

			JsonObject[]? localizationTargetsArray;
			if (rawObject.TryGetObjectArrayField("LocalizationTargets", out localizationTargetsArray))
			{
				LocalizationTargets = Array.ConvertAll(localizationTargetsArray, x => LocalizationTargetDescriptor.FromJsonObject(x));
			}

			rawObject.TryGetStringField("VersePath", out VersePath);

			VerseScope pluginVerseScope;
			if (rawObject.TryGetEnumField<VerseScope>("VerseScope", out pluginVerseScope))
			{
				VerseScope = pluginVerseScope;
			}

			uint pluginVerseVersion;
			if (rawObject.TryGetUnsignedIntegerField("VerseVersion", out pluginVerseVersion))
			{
				VerseVersion = pluginVerseVersion;
			}

			bool pluginEnableVerseAssetReflection;
			if (rawObject.TryGetBoolField("EnableVerseAssetReflection", out pluginEnableVerseAssetReflection))
			{
				EnableVerseAssetReflection = pluginEnableVerseAssetReflection;
			}

			bool pluginEnableSceneGraph;
			if (rawObject.TryGetBoolField("EnableSceneGraph", out pluginEnableSceneGraph))
			{
				EnableSceneGraph = pluginEnableSceneGraph;
			}

			bool pluginEnableSceneGraphAnimation;
			if (rawObject.TryGetBoolField("EnableSceneGraphAnimation", out pluginEnableSceneGraphAnimation))
			{
				EnableSceneGraphAnimation = pluginEnableSceneGraphAnimation;
			}

			bool pluginEnableVerseAssetRedirectorReflection;
			if (rawObject.TryGetBoolField("EnableVerseAssetRedirectorReflection", out pluginEnableVerseAssetRedirectorReflection))
			{
				EnableVerseAssetRedirectorReflection = pluginEnableVerseAssetRedirectorReflection;
			}

			VerseAssetAccessSpecifier pluginAssetAccessSpecifier;
			if (rawObject.TryGetEnumField<VerseAssetAccessSpecifier>("DefaultVerseAssetAccessSpecifier", out pluginAssetAccessSpecifier))
			{
				DefaultVerseAssetAccessSpecifier = pluginAssetAccessSpecifier;
			}

			bool enabledByDefaultValue;
			if (rawObject.TryGetBoolField("EnabledByDefault", out enabledByDefaultValue))
			{
				EnabledByDefault = enabledByDefaultValue;
			}

			rawObject.TryGetBoolField("CanContainContent", out CanContainContent);
			rawObject.TryGetBoolField("CanContainVerse", out CanContainVerse);
			rawObject.TryGetBoolField("IsBetaVersion", out IsBetaVersion);
			rawObject.TryGetBoolField("IsExperimentalVersion", out IsExperimentalVersion);
			rawObject.TryGetBoolField("Installed", out Installed);

			bool canBeUsedWithUnrealHeaderTool;
			if (rawObject.TryGetBoolField("CanBeUsedWithUnrealHeaderTool", out canBeUsedWithUnrealHeaderTool) && canBeUsedWithUnrealHeaderTool)
			{
				Array.Resize(ref SupportedPrograms, (SupportedPrograms == null) ? 1 : SupportedPrograms.Length + 1);
				SupportedPrograms[^1] = "UnrealHeaderTool";
			}

			rawObject.TryGetBoolField("RequiresBuildPlatform", out RequiresBuildPlatform);
			rawObject.TryGetBoolField("Sealed", out IsSealed);
			rawObject.TryGetBoolField("NoCode", out NoCode);
			rawObject.TryGetBoolField("MergeModules", out MergeModules);
			rawObject.TryGetBoolField("NoGameFeatureContent", out NoGameFeatureContent);
			rawObject.TryGetBoolField("ExplicitlyLoaded", out ExplicitlyLoaded);
			rawObject.TryGetBoolField("TestPlugin", out TestPlugin);
			rawObject.TryGetBoolField("HasExplicitPlatforms", out HasExplicitPlatforms);

			CustomBuildSteps.TryRead(rawObject, "PreCleanSteps", out PreCleanSteps);
			CustomBuildSteps.TryRead(rawObject, "PostCleanSteps", out PostCleanSteps);
			CustomBuildSteps.TryRead(rawObject, "PreBuildSteps", out PreBuildSteps);
			CustomBuildSteps.TryRead(rawObject, "PostBuildSteps", out PostBuildSteps);

			JsonObject[]? pluginsArray;
			if (rawObject.TryGetObjectArrayField("Plugins", out pluginsArray))
			{
				Plugins = [.. Array.ConvertAll(pluginsArray, x => PluginReferenceDescriptor.FromJsonObject(x))];
			}

			JsonObject[]? disallowedPluginsArray;
			if (rawObject.TryGetObjectArrayField("DisallowedPlugins", out disallowedPluginsArray))
			{
				DisallowedPlugins = Array.ConvertAll(disallowedPluginsArray, x => x.GetStringField("Name"));
			}
			else
			{
				// Backwards compatibility still check for a simple array.
				rawObject.TryGetStringArrayField("DisallowedPlugins", out DisallowedPlugins);
			}
		}

		/// <summary>
		/// Creates a plugin descriptor from a file on disk preserving all custom fields in the file.
		/// </summary>
		/// <param name="fileName">The filename to read</param>
		/// <returns>New plugin descriptor</returns>
		public static PluginDescriptor FromFile(FileReference fileName)
		{
			try
			{
				JsonObject rawObject = JsonObject.Read(fileName);

				PluginDescriptor descriptor = new(rawObject, fileName);
				descriptor.Validate(fileName);
				return descriptor;
			}
			catch (JsonException ex)
			{
				throw new JsonException($"{ex.Message} (in {fileName})", fileName.FullName, ex.LineNumber, ex.BytePositionInLine, ex);
			}
		}

		/// <summary>
		/// Saves the descriptor to disk. This only saves the default fields in a .uplugin and does not account for cusotm fields.
		/// </summary>
		/// <param name="fileName">The filename to write to</param>
		public void Save(string fileName)
		{
			using (JsonWriter writer = new(fileName))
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
		/// <param name="writer">The writer to receive plugin data</param>
		public void Write(JsonWriter writer)
		{
			writer.WriteValue("FileVersion", (int)ProjectDescriptorVersion.Latest);
			writer.WriteValue("Version", Version);
			writer.WriteValue("VersionName", VersionName);
			writer.WriteValue("FriendlyName", FriendlyName);
			writer.WriteValue("Description", Description);
			writer.WriteValue("Category", Category);
			writer.WriteValue("CreatedBy", CreatedBy);
			writer.WriteValue("CreatedByURL", CreatedByURL);
			writer.WriteValue("DocsURL", DocsURL);
			writer.WriteValue("MarketplaceURL", MarketplaceURL);
			writer.WriteValue("SupportURL", SupportURL);
			if (!String.IsNullOrEmpty(EngineVersion))
			{
				writer.WriteValue("EngineVersion", EngineVersion);
			}
			if (!String.IsNullOrEmpty(DeprecatedEngineVersion))
			{
				writer.WriteValue("DeprecatedEngineVersion", DeprecatedEngineVersion);
			}
			if (!String.IsNullOrEmpty(VersePath))
			{
				writer.WriteValue("VersePath", VersePath);
			}
			if (VerseScope != VerseScope.PublicUser)
			{
				writer.WriteValue("VerseScope", VerseScope.ToString());
			}
			if (VerseVersion.HasValue)
			{
				writer.WriteValue("VerseVersion", VerseVersion.Value);
			}
			if (EnableSceneGraph == true)
			{
				writer.WriteValue("EnableSceneGraph", true);
			}
			if (EnableSceneGraphAnimation == true)
			{
				writer.WriteValue("EnableSceneGraphAnimation", true);
			}
			if (EnableVerseAssetReflection == true)
			{
				writer.WriteValue("EnableVerseAssetReflection", true);
			}
			if (EnabledByDefault.HasValue)
			{
				writer.WriteValue("EnabledByDefault", EnabledByDefault.Value);
			}
			writer.WriteValue("CanContainContent", CanContainContent);
			if (CanContainVerse)
			{
				writer.WriteValue("CanContainVerse", CanContainVerse);
			}
			if (IsBetaVersion)
			{
				writer.WriteValue("IsBetaVersion", IsBetaVersion);
			}
			if (IsExperimentalVersion)
			{
				writer.WriteValue("IsExperimentalVersion", IsExperimentalVersion);
			}
			if (Installed)
			{
				writer.WriteValue("Installed", Installed);
			}

			if (RequiresBuildPlatform)
			{
				writer.WriteValue("RequiresBuildPlatform", RequiresBuildPlatform);
			}

			if (IsSealed)
			{
				writer.WriteValue("Sealed", IsSealed);
			}

			if (NoCode)
			{
				writer.WriteValue("NoCode", NoCode);
			}

			if (MergeModules)
			{
				writer.WriteValue("MergeModules", MergeModules);
			}

			if (NoGameFeatureContent)
			{
				writer.WriteValue("NoGameFeatureContent", NoGameFeatureContent);
			}

			if (ExplicitlyLoaded)
			{
				writer.WriteValue("ExplicitlyLoaded", ExplicitlyLoaded);
			}

			if (TestPlugin)
			{
				writer.WriteValue("TestPlugin", TestPlugin);
			}

			if (HasExplicitPlatforms)
			{
				writer.WriteValue("HasExplicitPlatforms", HasExplicitPlatforms);
			}

			if (SupportedTargetPlatforms != null && SupportedTargetPlatforms.Count > 0)
			{
				writer.WriteStringArrayField("SupportedTargetPlatforms", [.. SupportedTargetPlatforms.Select<UnrealTargetPlatform, string>(x => x.ToString())]);
			}

			if (SupportedPrograms != null && SupportedPrograms.Length > 0)
			{
				writer.WriteStringArrayField("SupportedPrograms", SupportedPrograms);
			}
			if (IsPluginExtension)
			{
				writer.WriteValue("bIsPluginExtension", IsPluginExtension);
			}

			if (Modules != null && Modules.Count > 0)
			{
				ModuleDescriptor.WriteArray(writer, "Modules", [.. Modules]);
			}

			LocalizationTargetDescriptor.WriteArray(writer, "LocalizationTargets", LocalizationTargets);

			PreCleanSteps?.Write(writer, "PreCleanSteps");

			PostCleanSteps?.Write(writer, "PostCleanSteps");

			PreBuildSteps?.Write(writer, "PreBuildSteps");

			PostBuildSteps?.Write(writer, "PostBuildSteps");

			if (Plugins != null && Plugins.Count > 0)
			{
				PluginReferenceDescriptor.WriteArray(writer, "Plugins", [.. Plugins]);
			}

			if (DisallowedPlugins != null && DisallowedPlugins.Length > 0)
			{
				writer.WriteStringArrayField("DisallowedPlugins", DisallowedPlugins);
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
			if (EnableSceneGraph == true)
			{
				_cachedJson.AddOrSetFieldValue("EnableSceneGraph", true);
			}
			if (EnableSceneGraphAnimation == true)
			{
				_cachedJson.AddOrSetFieldValue("EnableSceneGraphAnimation", true);
			}
			if (EnableVerseAssetReflection == true)
			{
				_cachedJson.AddOrSetFieldValue("EnableVerseAssetReflection", true);
			}
			if (EnabledByDefault.HasValue)
			{
				_cachedJson.AddOrSetFieldValue("EnabledByDefault", EnabledByDefault.Value);
			}
			_cachedJson.AddOrSetFieldValue("CanContainContent", CanContainContent);
			if (CanContainVerse)
			{
				_cachedJson.AddOrSetFieldValue("CanContainVerse", CanContainVerse);
			}
			if (IsBetaVersion)
			{
				_cachedJson.AddOrSetFieldValue("IsBetaVersion", IsBetaVersion);
			}
			if (IsExperimentalVersion)
			{
				_cachedJson.AddOrSetFieldValue("IsExperimentalVersion", IsExperimentalVersion);
			}
			if (Installed)
			{
				_cachedJson.AddOrSetFieldValue("Installed", Installed);
			}

			if (RequiresBuildPlatform)
			{
				_cachedJson.AddOrSetFieldValue("RequiresBuildPlatform", RequiresBuildPlatform);
			}

			if (IsSealed)
			{
				_cachedJson.AddOrSetFieldValue("Sealed", IsSealed);
			}

			if (MergeModules)
			{
				_cachedJson.AddOrSetFieldValue("MergeModules", MergeModules);
			}
			else
			{
				_cachedJson.RemoveField("MergeModules");
			}

			if (ExplicitlyLoaded)
			{
				_cachedJson.AddOrSetFieldValue("ExplicitlyLoaded", ExplicitlyLoaded);
			}

			if (TestPlugin)
			{
				_cachedJson.AddOrSetFieldValue("TestPlugin", TestPlugin);
			}

			if (HasExplicitPlatforms)
			{
				_cachedJson.AddOrSetFieldValue("HasExplicitPlatforms", HasExplicitPlatforms);
			}

			if (SupportedTargetPlatforms != null && SupportedTargetPlatforms.Count > 0)
			{
				_cachedJson.AddOrSetFieldValue("SupportedTargetPlatforms", SupportedTargetPlatforms.Select<UnrealTargetPlatform, string>(x => x.ToString()).ToArray());
			}

			if (SupportedPrograms != null && SupportedPrograms.Length > 0)
			{
				_cachedJson.AddOrSetFieldValue("SupportedPrograms", SupportedPrograms);
			}
			if (IsPluginExtension)
			{
				_cachedJson.AddOrSetFieldValue("bIsPluginExtension", IsPluginExtension);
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
		/// <param name="fileName">File containing the plugin</param>
		public void Validate(FileReference fileName)
		{
			if (Modules != null)
			{
				foreach (ModuleDescriptor module in Modules)
				{
					module.Validate(fileName);
				}

				if (IsPluginExtension)
				{
					foreach (ModuleDescriptor childModule in Modules)
					{
						if (childModule.HasExplicitPlatforms && childModule.PlatformAllowList != null && childModule.PlatformAllowList.Count == 0)
						{
							// The order that child plugins are merged into the parent is undefined - there is no hierarchy. Only the PlatformAllowList and PlatformDenyList are currently merged into the parent
							// Having an explicity-empty list here suggests someone is trying to create a hierarchy and may get caught out if their module declaration also includes TargetAllowList, ProgramAllowList etc. as these properties will be ignored
							Log.TraceWarningOnce(fileName, $"Plugin extensions should not declare HasExplicitPlatforms with an empty PlatformAllowList. (module {childModule.Name})");
						}
					}
				}
			}
		}

		/// <summary>
		/// Determines if this reference enables the plugin for a given platform
		/// </summary>
		/// <param name="platform">The platform to check</param>
		/// <returns>True if the plugin should be enabled</returns>
		public bool SupportsTargetPlatform(UnrealTargetPlatform platform)
		{
			if (HasExplicitPlatforms)
			{
				return SupportedTargetPlatforms != null && SupportedTargetPlatforms.Contains(platform);
			}
			else
			{
				return SupportedTargetPlatforms == null || SupportedTargetPlatforms.Count == 0 || SupportedTargetPlatforms.Contains(platform);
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
		/// <param name="name">The name of the module</param>
		/// <param name="platform">The platform being compiled for</param>
		/// <param name="configuration">The target configuration being compiled for</param>
		/// <param name="targetName">Name of the target being built</param>
		/// <param name="targetType">The type of the target being compiled</param>
		/// <param name="buildDeveloperTools">Whether the configuration includes developer tools (typically UEBuildConfiguration.bBuildDeveloperTools for UBT callers)</param>
		/// <param name="buildRequiresCookedData">Whether the configuration requires cooked content (typically UEBuildConfiguration.bBuildRequiresCookedData for UBT callers)</param>
		/// <param name="architectures">The architectures being built</param>
		/// <param name="invalidReason">Out parameter, reason why this plugin module is invalid</param>
		public bool IsModuleCompiledInConfiguration(string name, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, string targetName, TargetType targetType, bool buildDeveloperTools, bool buildRequiresCookedData, UnrealArchitectures? architectures, [NotNullWhen(false)] out string? invalidReason)
		{
			IEnumerable<ModuleDescriptor>? descriptors = Modules?.Where(x => x.Name == name);
			if (descriptors == null)
			{
				invalidReason = null;
				return true;
			}

			HashSet<string> invalidReasons = [];

			foreach (ModuleDescriptor moduleInfo in descriptors)
			{
				if (!moduleInfo.IsCompiledInConfiguration(platform, configuration, targetName, targetType, buildDeveloperTools, buildRequiresCookedData, architectures, out string? moduleInvalidReason))
				{
					invalidReasons.Add(moduleInvalidReason);
				}
				else
				{
					invalidReason = null;
					return true;
				}
			}

			invalidReason = invalidReasons.Count != 0 ? String.Join(", ", invalidReasons.Order()) : null;
			return invalidReason == null;
		}
	}
}
