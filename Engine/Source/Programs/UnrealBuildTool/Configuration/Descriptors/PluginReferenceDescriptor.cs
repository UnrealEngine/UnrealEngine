// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Representation of a reference to a plugin from a project file
	/// </summary>
	[DebuggerDisplay("Name={Name}")]
	public class PluginReferenceDescriptor
	{
		/// <summary>
		/// Name of the plugin
		/// </summary>
		public string Name { get; set; }

		/// <summary>
		/// Whether it should be enabled by default
		/// </summary>
		public bool Enabled { get; set; }

		/// <summary>
		/// Whether this plugin is optional, and the game should silently ignore it not being present
		/// </summary>
		public bool Optional { get; set; }

		/// <summary>
		/// Whether this plugin should be activated, if it is a Game Feature Plugin
		/// </summary>
		public bool Activate { get; set; }

		/// <summary>
		/// Description of the plugin for users that do not have it installed.
		/// </summary>
		public string? Description { get; set; }

#pragma warning disable CA1056 // URI-like properties should not be strings - URL is not processed, so does not need to be modelled or validated
		/// <summary>
		/// URL for this plugin on the marketplace, if the user doesn't have it installed.
		/// </summary>
		public string? MarketplaceURL { get; set; }
#pragma warning restore CA1056

		/// <summary>
		/// If enabled, list of platforms for which the plugin should be enabled (or all platforms if blank).
		/// </summary>
		public string[]? PlatformAllowList { get; set; }

		/// <summary>
		/// If enabled, list of platforms for which the plugin should be disabled.
		/// </summary>
		public string[]? PlatformDenyList { get; set; }

		/// <summary>
		/// If enabled, list of target configurations for which the plugin should be enabled (or all target configurations if blank).
		/// </summary>
		public UnrealTargetConfiguration[]? TargetConfigurationAllowList { get; set; }

		/// <summary>
		/// If enabled, list of target configurations for which the plugin should be disabled.
		/// </summary>
		public UnrealTargetConfiguration[]? TargetConfigurationDenyList { get; set; }

		/// <summary>
		/// If enabled, list of targets for which the plugin should be enabled (or all targets if blank).
		/// </summary>
		public TargetType[]? TargetAllowList { get; set; }

		/// <summary>
		/// If enabled, list of targets for which the plugin should be disabled.
		/// </summary>
		public TargetType[]? TargetDenyList { get; set; }

		/// <summary>
		/// Overrides the loading phase in uplugin so that a plugin can be explicitly loaded for specified targets.
		/// </summary>
		public TargetType[]? TargetsToExplicitlyLoad { get; set; }

		/// <summary>
		/// The list of supported platforms for this plugin. This field is copied from the plugin descriptor, and supplements the user's allowed/denied platforms.
		/// </summary>
		public string[]? SupportedTargetPlatforms { get; set; }

		/// <summary>
		/// When true, empty SupportedTargetPlatforms and PlatformAllowList are interpreted as 'no platforms' with the expectation that explicit platforms will be added in plugin platform extensions
		/// </summary>
		public bool HasExplicitPlatforms { get; set; }

		/// <summary>
		/// When set, specifies a specific version of the plugin that this references.
		/// </summary>
		public int? RequestedVersion { get; set; }

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inName">Name of the plugin</param>
		/// <param name="inMarketplaceURL">The marketplace URL for plugins which are not installed</param>
		/// <param name="inEnabled">Whether the plugin is enabled</param>
#pragma warning disable CA1054 // URI parameters should not be strings - URL is not processed, so does not need to be modelled or validated
		public PluginReferenceDescriptor(string inName, string? inMarketplaceURL, bool inEnabled)
#pragma warning restore CA1054
		{
			Name = inName;
			MarketplaceURL = inMarketplaceURL;
			Enabled = inEnabled;
		}

		/// <summary>
		/// Construct a PluginReferenceDescriptor from a Json object
		/// </summary>
		/// <param name="writer">The writer for output fields</param>
		public void Write(JsonWriter writer)
		{
			writer.WriteObjectStart();
			writer.WriteValue("Name", Name);
			writer.WriteValue("Enabled", Enabled);
			if (Enabled && Optional)
			{
				writer.WriteValue("Optional", Optional);
			}
			if (Enabled && Activate)
			{
				writer.WriteValue("Activate", Activate);
			}
			if (!String.IsNullOrEmpty(Description))
			{
				writer.WriteValue("Description", Description);
			}
			if (!String.IsNullOrEmpty(MarketplaceURL))
			{
				writer.WriteValue("MarketplaceURL", MarketplaceURL);
			}
			if (PlatformAllowList != null && PlatformAllowList.Length > 0)
			{
				writer.WriteStringArrayField("PlatformAllowList", [.. PlatformAllowList.Select(x => x.ToString())]);
			}
			if (PlatformDenyList != null && PlatformDenyList.Length > 0)
			{
				writer.WriteStringArrayField("PlatformDenyList", [.. PlatformDenyList.Select(x => x.ToString())]);
			}
			if (TargetConfigurationAllowList != null && TargetConfigurationAllowList.Length > 0)
			{
				writer.WriteEnumArrayField("TargetConfigurationAllowList", TargetConfigurationAllowList);
			}
			if (TargetConfigurationDenyList != null && TargetConfigurationDenyList.Length > 0)
			{
				writer.WriteEnumArrayField("TargetConfigurationDenyList", TargetConfigurationDenyList);
			}
			if (TargetAllowList != null && TargetAllowList.Length > 0)
			{
				writer.WriteEnumArrayField("TargetAllowList", TargetAllowList);
			}
			if (TargetDenyList != null && TargetDenyList.Length > 0)
			{
				writer.WriteEnumArrayField("TargetDenyList", TargetDenyList);
			}
			if (TargetsToExplicitlyLoad != null && TargetsToExplicitlyLoad.Length > 0)
			{
				writer.WriteEnumArrayField("TargetsToExplicitlyLoad", TargetsToExplicitlyLoad);
			}
			if (SupportedTargetPlatforms != null && SupportedTargetPlatforms.Length > 0)
			{
				writer.WriteStringArrayField("SupportedTargetPlatforms", [.. SupportedTargetPlatforms.Select(x => x.ToString())]);
			}
			if (HasExplicitPlatforms)
			{
				writer.WriteValue("HasExplicitPlatforms", HasExplicitPlatforms);
			}
			if (Enabled && RequestedVersion != null)
			{
				writer.WriteValue("Version", RequestedVersion.Value);
			}
			writer.WriteObjectEnd();
		}

		private JsonObject ToJsonObject()
		{
			JsonObject pluginReferenceObject = new();
			pluginReferenceObject.AddOrSetFieldValue("Name", Name);
			pluginReferenceObject.AddOrSetFieldValue("Enabled", Enabled);
			if (Enabled && Optional)
			{
				pluginReferenceObject.AddOrSetFieldValue("Optional", Optional);
			}
			if (Enabled && Activate)
			{
				pluginReferenceObject.AddOrSetFieldValue("Activate", Activate);
			}
			if (!String.IsNullOrEmpty(Description))
			{
				pluginReferenceObject.AddOrSetFieldValue("Description", Description);
			}
			if (!String.IsNullOrEmpty(MarketplaceURL))
			{
				pluginReferenceObject.AddOrSetFieldValue("MarketplaceURL", MarketplaceURL);
			}
			if (PlatformAllowList != null && PlatformAllowList.Length > 0)
			{
				pluginReferenceObject.AddOrSetFieldValue("PlatformAllowList", PlatformAllowList.Select(x => x.ToString()).ToArray());
			}
			if (PlatformDenyList != null && PlatformDenyList.Length > 0)
			{
				pluginReferenceObject.AddOrSetFieldValue("PlatformDenyList", PlatformDenyList.Select(x => x.ToString()).ToArray());
			}
			if (TargetConfigurationAllowList != null && TargetConfigurationAllowList.Length > 0)
			{
				pluginReferenceObject.AddOrSetFieldValue("TargetConfigurationAllowList", TargetConfigurationAllowList);
			}
			if (TargetConfigurationDenyList != null && TargetConfigurationDenyList.Length > 0)
			{
				pluginReferenceObject.AddOrSetFieldValue("TargetConfigurationDenyList", TargetConfigurationDenyList);
			}
			if (TargetAllowList != null && TargetAllowList.Length > 0)
			{
				pluginReferenceObject.AddOrSetFieldValue("TargetAllowList", TargetAllowList);
			}
			if (TargetDenyList != null && TargetDenyList.Length > 0)
			{
				pluginReferenceObject.AddOrSetFieldValue("TargetDenyList", TargetDenyList);
			}
			if (TargetsToExplicitlyLoad != null && TargetsToExplicitlyLoad.Length > 0)
			{
				pluginReferenceObject.AddOrSetFieldValue("TargetsToExplicitlyLoad", TargetsToExplicitlyLoad);
			}
			if (SupportedTargetPlatforms != null && SupportedTargetPlatforms.Length > 0)
			{
				pluginReferenceObject.AddOrSetFieldValue("SupportedTargetPlatforms", SupportedTargetPlatforms.Select(x => x.ToString()).ToArray());
			}
			if (HasExplicitPlatforms)
			{
				pluginReferenceObject.AddOrSetFieldValue("HasExplicitPlatforms", HasExplicitPlatforms);
			}
			if (Enabled && RequestedVersion != null)
			{
				pluginReferenceObject.AddOrSetFieldValue("Version", RequestedVersion.Value);
			}
			return pluginReferenceObject;
		}

		/// <summary>
		/// Write an array of module descriptors
		/// </summary>
		/// <param name="writer">The Json writer to output to</param>
		/// <param name="name">Name of the array</param>
		/// <param name="plugins">Array of plugins</param>
		public static void WriteArray(JsonWriter writer, string name, PluginReferenceDescriptor[]? plugins)
		{
			if (plugins != null && plugins.Length > 0)
			{
				writer.WriteArrayStart(name);
				foreach (PluginReferenceDescriptor plugin in plugins)
				{
					plugin.Write(writer);
				}
				writer.WriteArrayEnd();
			}
		}

		/// <summary>
		/// Updates the json object with an array of plugin descriptors.
		/// </summary>
		/// <param name="inObject">The Json object to update.</param>
		/// <param name="name">Name of the array</param>
		/// <param name="plugins">Array of plugins</param>
		public static void UpdateJson(JsonObject inObject, string name, PluginReferenceDescriptor[]? plugins)
		{
			if (plugins != null && plugins.Length > 0)
			{
				JsonObject[] jsonObjects = [.. plugins.Select(x => x.ToJsonObject())];
				inObject.AddOrSetFieldValue(name, jsonObjects);
			}
		}

		/// <summary>
		/// Checks the given platform names array and logs a message about any that are not known. This may simply be due to not having the platform synced in Engine/Platforms/[PlatformName].
		/// </summary>
		/// <param name="platformNames"></param>
		private void VerifyPlatformNames(string[]? platformNames)
		{
			if (platformNames != null)
			{
				foreach (string platformName in platformNames)
				{
					if (!UnrealTargetPlatform.TryParse(platformName, out _))
					{
						Log.TraceLogOnce("Ignoring unknown platform '{0}' (referenced via a project's plugin descriptor for '{1}')", platformName, Name);
					}
				}
			}
		}

		/// <summary>
		/// Construct a PluginReferenceDescriptor from a Json object
		/// </summary>
		/// <param name="rawObject">The Json object containing a plugin reference descriptor</param>
		/// <returns>New PluginReferenceDescriptor object</returns>
		public static PluginReferenceDescriptor FromJsonObject(JsonObject rawObject)
		{
			string? pluginReferenceName = null;
			try
			{
				pluginReferenceName = rawObject.GetStringField("Name");

				PluginReferenceDescriptor descriptor = new(pluginReferenceName, null, rawObject.GetBoolField("Enabled"));
				if (rawObject.TryGetBoolField("Optional", out bool optional))
				{
					descriptor.Optional = optional;
				}
				if (rawObject.TryGetBoolField("Activate", out bool activate))
				{
					descriptor.Activate = activate;
				}
				if (rawObject.TryGetStringField("Description", out string? description))
				{
					descriptor.Description = description;
				}
				if (rawObject.TryGetStringField("MarketplaceURL", out string? marketplaceURL))
				{
					descriptor.MarketplaceURL = marketplaceURL;
				}

				// Only parse platform information if enabled
				if (descriptor.Enabled)
				{
					if (rawObject.TryGetStringArrayFieldWithDeprecatedFallback("PlatformAllowList", "WhitelistPlatforms", out string[]? platformAllowList))
					{
						descriptor.PlatformAllowList = platformAllowList;
					}
					if (rawObject.TryGetStringArrayFieldWithDeprecatedFallback("PlatformDenyList", "BlacklistPlatforms", out string[]? platformDenyList))
					{
						descriptor.PlatformDenyList = platformDenyList;
					}

					descriptor.TargetAllowList = rawObject.GetEnumArrayFieldWithDeprecatedFallback<TargetType>("TargetAllowList", "WhitelistTargets");
					descriptor.TargetDenyList = rawObject.GetEnumArrayFieldWithDeprecatedFallback<TargetType>("TargetDenyList", "BlacklistTargets");
					descriptor.TargetConfigurationAllowList = rawObject.GetEnumArrayFieldWithDeprecatedFallback<UnrealTargetConfiguration>("TargetConfigurationAllowList", "WhitelistTargetConfigurations");
					descriptor.TargetConfigurationDenyList = rawObject.GetEnumArrayFieldWithDeprecatedFallback<UnrealTargetConfiguration>("TargetConfigurationDenyList", "BlacklistTargetConfigurations");

					if (rawObject.TryGetEnumArrayField<TargetType>("TargetsToExplicitlyLoad", out TargetType[]? targetsToExplicitlyLoad))
					{
						descriptor.TargetsToExplicitlyLoad = targetsToExplicitlyLoad;
					}
					if (rawObject.TryGetStringArrayField("SupportedTargetPlatforms", out string[]? supportedTargetPlatforms))
					{
						descriptor.SupportedTargetPlatforms = supportedTargetPlatforms;
					}
					if (rawObject.TryGetBoolField("HasExplicitPlatforms", out bool hasExplicitPlatforms))
					{
						descriptor.HasExplicitPlatforms = hasExplicitPlatforms;
					}

					int requestedVersion = -1;
					if (rawObject.TryGetIntegerField("Version", out requestedVersion))
					{
						descriptor.RequestedVersion = requestedVersion;
					}

					descriptor.VerifyPlatformNames(descriptor.PlatformAllowList);
					descriptor.VerifyPlatformNames(descriptor.PlatformDenyList);
					descriptor.VerifyPlatformNames(descriptor.SupportedTargetPlatforms);
				}

				return descriptor;
			}
			catch (Exception ex)
			{
				ExceptionUtils.AddContext(ex, "while parsing plugin reference descriptor '{0}'", pluginReferenceName ?? "<unknown>");
				throw;
			}
		}

		/// <summary>
		/// Determines if this reference enables the plugin for a given platform
		/// </summary>
		/// <param name="platform">The platform to check</param>
		/// <returns>True if the plugin should be enabled</returns>
		public bool IsEnabledForPlatform(UnrealTargetPlatform platform)
		{
			if (!Enabled)
			{
				return false;
			}
			if (HasExplicitPlatforms)
			{
				if (PlatformAllowList == null || !PlatformAllowList.Contains(platform.ToString()))
				{
					return false;
				}
			}
			else if (PlatformAllowList != null && PlatformAllowList.Length > 0 && !PlatformAllowList.Contains(platform.ToString()))
			{
				return false;
			}
			if (PlatformDenyList != null && PlatformDenyList.Contains(platform.ToString()))
			{
				return false;
			}
			return true;
		}

		/// <summary>
		/// Determines if this reference enables the plugin for a given target configuration
		/// </summary>
		/// <param name="targetConfiguration">The target configuration to check</param>
		/// <returns>True if the plugin should be enabled</returns>
		public bool IsEnabledForTargetConfiguration(UnrealTargetConfiguration targetConfiguration)
		{
			if (!Enabled)
			{
				return false;
			}
			if (TargetConfigurationAllowList != null && TargetConfigurationAllowList.Length > 0 && !TargetConfigurationAllowList.Contains(targetConfiguration))
			{
				return false;
			}
			if (TargetConfigurationDenyList != null && TargetConfigurationDenyList.Contains(targetConfiguration))
			{
				return false;
			}
			return true;
		}

		/// <summary>
		/// Determines if this reference enables the plugin for a given target
		/// </summary>
		/// <param name="target">The target to check</param>
		/// <returns>True if the plugin should be enabled</returns>
		public bool IsEnabledForTarget(TargetType target)
		{
			if (!Enabled)
			{
				return false;
			}
			if (TargetAllowList != null && TargetAllowList.Length > 0 && !TargetAllowList.Contains(target))
			{
				return false;
			}
			if (TargetDenyList != null && TargetDenyList.Contains(target))
			{
				return false;
			}
			return true;
		}

		/// <summary>
		/// Determines if this reference is valid for the given target platform.
		/// </summary>
		/// <param name="platform">The platform to check</param>
		/// <returns>True if the plugin for this target platform</returns>
		public bool IsSupportedTargetPlatform(UnrealTargetPlatform platform)
		{
			if (HasExplicitPlatforms)
			{
				return SupportedTargetPlatforms != null && SupportedTargetPlatforms.Contains(platform.ToString());
			}
			else
			{
				return SupportedTargetPlatforms == null || SupportedTargetPlatforms.Length == 0 || SupportedTargetPlatforms.Contains(platform.ToString());
			}
		}
	}
}
