// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Stores custom build steps to be executed by a project or plugin
	/// </summary>
	public class CustomBuildSteps
	{
		readonly Dictionary<UnrealTargetPlatform, string[]> _hostPlatformToCommands = [];

		/// <summary>
		/// Construct a custom build steps object from a Json object.
		/// </summary>
		public CustomBuildSteps(JsonObject rawObject)
		{
			foreach (string hostPlatformName in rawObject.KeyNames)
			{
				UnrealTargetPlatform platform;
				if (UnrealTargetPlatform.TryParse(hostPlatformName, out platform))
				{
					_hostPlatformToCommands.Add(platform, rawObject.GetStringArrayField(hostPlatformName));
				}
			}
		}

		/// <summary>
		/// Reads a list of build steps from a Json project or plugin descriptor
		/// </summary>
		/// <param name="rawObject">The json descriptor object</param>
		/// <param name="fieldName">Name of the field to read</param>
		/// <param name="outBuildSteps">Output variable to store the sorted dictionary that was read</param>
		/// <returns>True if the field was read (and OutBuildSteps is set), false otherwise.</returns>
		public static bool TryRead(JsonObject rawObject, string fieldName, [NotNullWhen(true)] out CustomBuildSteps? outBuildSteps)
		{
			JsonObject? buildStepsObject;
			if (rawObject.TryGetObjectField(fieldName, out buildStepsObject))
			{
				outBuildSteps = new CustomBuildSteps(buildStepsObject);
				return true;
			}
			else
			{
				outBuildSteps = null;
				return false;
			}
		}

		/// <summary>
		/// Reads a list of build steps from a Json project or plugin descriptor
		/// </summary>
		/// <param name="writer">Writer to receive json output</param>
		/// <param name="fieldName">Name of the field to read</param>
		/// <returns>True if the field was read (and OutBuildSteps is set), false otherwise.</returns>
		public void Write(JsonWriter writer, string fieldName)
		{
			writer.WriteObjectStart(fieldName);
			foreach (KeyValuePair<UnrealTargetPlatform, string[]> pair in _hostPlatformToCommands.OrderBy(x => x.Key.ToString()))
			{
				writer.WriteArrayStart(pair.Key.ToString());
				foreach (string line in pair.Value)
				{
					writer.WriteValue(line);
				}
				writer.WriteArrayEnd();
			}
			writer.WriteObjectEnd();
		}

		/// <summary>
		/// Converts this object to a JsonObject to be saved or manipulated.
		/// </summary>
		/// <returns>The JsonObject representation of this object.</returns>
		public JsonObject ToJsonObject()
		{
			JsonObject customBuildStepObject = new();
			foreach (KeyValuePair<UnrealTargetPlatform, string[]> pair in _hostPlatformToCommands.OrderBy(x => x.Key.ToString()))
			{
				customBuildStepObject.AddOrSetFieldValue(pair.Key.ToString(), pair.Value);
			}
			return customBuildStepObject;
		}

		/// <summary>
		/// Tries to get the commands for a given host platform
		/// </summary>
		/// <param name="hostPlatform">The host platform to look for</param>
		/// <param name="outCommands">Array of commands</param>
		/// <returns>True if a list of commands was generated</returns>
		public bool TryGetCommands(UnrealTargetPlatform hostPlatform, [NotNullWhen(true)] out string[]? outCommands)
		{
			string[]? commands;
			if (_hostPlatformToCommands.TryGetValue(hostPlatform, out commands) && commands.Length > 0)
			{
				outCommands = commands;
				return true;
			}
			else
			{
				outCommands = null;
				return false;
			}
		}
	}
}
