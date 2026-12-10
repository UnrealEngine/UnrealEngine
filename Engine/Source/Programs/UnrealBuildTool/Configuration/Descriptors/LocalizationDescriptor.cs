// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// 
	/// </summary>
	public enum LocalizationTargetDescriptorLoadingPolicy
	{
		/// <summary>
		/// 
		/// </summary>
		Never,

		/// <summary>
		/// 
		/// </summary>
		Always,

		/// <summary>
		/// 
		/// </summary>
		Editor,

		/// <summary>
		/// 
		/// </summary>
		Game,

		/// <summary>
		/// 
		/// </summary>
		PropertyNames,

		/// <summary>
		/// 
		/// </summary>
		ToolTips,
	};

	/// <summary>
	/// How this localization target should be generated during the localization gather pipeline
	/// </summary>
	public enum LocalizationConfigGenerationPolicy
	{
		/// <summary>
		/// This localization target should never have localization config files associated with it during the localization gather pipeline.
		/// </summary>
		Never,
		/// <summary>
		/// This localization target should only use user generated localization config files during the localization gather pipeline.
		/// </summary>
		User,
		/// <summary>
		/// Default auto-generated localization config files will be used to generate the localization target and localization content files during the localization gather pipeline
		/// </summary>
		Auto,
	}

	/// <summary>
	/// Description of a localization target.
	/// </summary>
	[DebuggerDisplay("Name={Name}")]
	public class LocalizationTargetDescriptor
	{
		/// <summary>
		/// Name of this target
		/// </summary>
		public string Name { get; }

		/// <summary>
		/// When should the localization data associated with a target should be loaded?
		/// </summary>
		public LocalizationTargetDescriptorLoadingPolicy LoadingPolicy { get; set; }

		/// <summary>
		/// How should this localization target's localization config files be generated during a localization gather.
		/// </summary>
		public LocalizationConfigGenerationPolicy ConfigGenerationPolicy { get; set; }
		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inName">Name of the target</param>
		/// <param name="inLoadingPolicy">When should the localization data associated with a target should be loaded?</param>
		public LocalizationTargetDescriptor(string inName, LocalizationTargetDescriptorLoadingPolicy inLoadingPolicy)
		{
			Name = inName;
			LoadingPolicy = inLoadingPolicy;
			// Older plugins and localization target descriptors won't have the generation policy. We default it to Never.
			ConfigGenerationPolicy = LocalizationConfigGenerationPolicy.Never;
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inName">The name of the localization target.</param>
		/// <param name="inLoadingPolicy"> When the localization data associated with this localization target should be loaded.</param>
		/// <param name="inGenerationPolicy">How the localization config files should be generated during a localization gather to create the localization data files.</param>
		public LocalizationTargetDescriptor(string inName, LocalizationTargetDescriptorLoadingPolicy inLoadingPolicy, LocalizationConfigGenerationPolicy inGenerationPolicy)
		{
			Name = inName;
			LoadingPolicy = inLoadingPolicy;
			ConfigGenerationPolicy = inGenerationPolicy;
		}

		/// <summary>
		/// Constructs a LocalizationTargetDescriptor from a Json object
		/// </summary>
		/// <param name="inObject"></param>
		/// <returns>The new localization target descriptor</returns>
		public static LocalizationTargetDescriptor FromJsonObject(JsonObject inObject)
		{
			LocalizationTargetDescriptor descriptor = new(inObject.GetStringField("Name"), inObject.GetEnumField<LocalizationTargetDescriptorLoadingPolicy>("LoadingPolicy"));
			LocalizationConfigGenerationPolicy policy;
			if (inObject.TryGetEnumField<LocalizationConfigGenerationPolicy>("ConfigGenerationPolicy", out policy))
			{
				descriptor.ConfigGenerationPolicy = policy;
			}
			return descriptor;
		}

		/// <summary>
		/// Write this target to a JsonWriter
		/// </summary>
		/// <param name="writer">Writer to output to</param>
		void Write(JsonWriter writer)
		{
			writer.WriteObjectStart();
			writer.WriteValue("Name", Name);
			writer.WriteValue("LoadingPolicy", LoadingPolicy.ToString());
			writer.WriteValue("ConfigGenerationPolicy", ConfigGenerationPolicy.ToString());
			writer.WriteObjectEnd();
		}

		JsonObject ToJsonObject()
		{
			JsonObject localizationTargetObject = new();
			localizationTargetObject.AddOrSetFieldValue("Name", Name);
			localizationTargetObject.AddOrSetFieldValue("LoadingPolicy", LoadingPolicy.ToString());
			localizationTargetObject.AddOrSetFieldValue("ConfigGenerationPolicy", ConfigGenerationPolicy.ToString());

			return localizationTargetObject;
		}

		/// <summary>
		/// Write an array of target descriptors
		/// </summary>
		/// <param name="writer">The Json writer to output to</param>
		/// <param name="name">Name of the array</param>
		/// <param name="targets">Array of targets</param>
		public static void WriteArray(JsonWriter writer, string name, LocalizationTargetDescriptor[]? targets)
		{
			if (targets != null && targets.Length > 0)
			{
				writer.WriteArrayStart(name);
				foreach (LocalizationTargetDescriptor target in targets)
				{
					target.Write(writer);
				}
				writer.WriteArrayEnd();
			}
		}

		/// <summary>
		/// Updates a JsonObject with an array of localization target descriptors.
		/// </summary>
		/// <param name="inObject">The Json object to update.</param>
		/// <param name="name">Name of the array</param>
		/// <param name="targets">Array of targets</param>
		public static void UpdateJson(JsonObject inObject, string name, LocalizationTargetDescriptor[]? targets)
		{
			if (targets != null && targets.Length > 0)
			{
				JsonObject[] jsonObjects = [.. targets.Select(x => x.ToJsonObject())];
				inObject.AddOrSetFieldValue(name, jsonObjects);
			}
			else
			{
				// The loaded plugin descriptor could have an existing localization target descriptor 
				// If we remove it in memory, we should try and also remove it from the cached json in this case 
				inObject.RemoveField(name);
			}
		}
	}
}
