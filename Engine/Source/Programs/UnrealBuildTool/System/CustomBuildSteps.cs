// Copyright Epic Games, Inc. All Rights Reserved.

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
		public CustomBuildSteps(JsonObject RawObject)
		{
			foreach (string hostPlatformName in RawObject.KeyNames)
			{
				UnrealTargetPlatform platform;
				if (UnrealTargetPlatform.TryParse(hostPlatformName, out platform))
				{
					_hostPlatformToCommands.Add(platform, RawObject.GetStringArrayField(hostPlatformName));
				}
			}
		}

		/// <summary>
		/// Reads a list of build steps from a Json project or plugin descriptor
		/// </summary>
		/// <param name="RawObject">The json descriptor object</param>
		/// <param name="FieldName">Name of the field to read</param>
		/// <param name="OutBuildSteps">Output variable to store the sorted dictionary that was read</param>
		/// <returns>True if the field was read (and OutBuildSteps is set), false otherwise.</returns>
		public static bool TryRead(JsonObject RawObject, string FieldName, [NotNullWhen(true)] out CustomBuildSteps? OutBuildSteps)
		{
			JsonObject? buildStepsObject;
			if (RawObject.TryGetObjectField(FieldName, out buildStepsObject))
			{
				OutBuildSteps = new CustomBuildSteps(buildStepsObject);
				return true;
			}
			else
			{
				OutBuildSteps = null;
				return false;
			}
		}

		/// <summary>
		/// Reads a list of build steps from a Json project or plugin descriptor
		/// </summary>
		/// <param name="Writer">Writer to receive json output</param>
		/// <param name="FieldName">Name of the field to read</param>
		/// <returns>True if the field was read (and OutBuildSteps is set), false otherwise.</returns>
		public void Write(JsonWriter Writer, string FieldName)
		{
			Writer.WriteObjectStart(FieldName);
			foreach (KeyValuePair<UnrealTargetPlatform, string[]> pair in _hostPlatformToCommands.OrderBy(x => x.Key.ToString()))
			{
				Writer.WriteArrayStart(pair.Key.ToString());
				foreach (string line in pair.Value)
				{
					Writer.WriteValue(line);
				}
				Writer.WriteArrayEnd();
			}
			Writer.WriteObjectEnd();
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
		/// <param name="HostPlatform">The host platform to look for</param>
		/// <param name="OutCommands">Array of commands</param>
		/// <returns>True if a list of commands was generated</returns>
		public bool TryGetCommands(UnrealTargetPlatform HostPlatform, [NotNullWhen(true)] out string[]? OutCommands)
		{
			string[]? commands;
			if (_hostPlatformToCommands.TryGetValue(HostPlatform, out commands) && commands.Length > 0)
			{
				OutCommands = commands;
				return true;
			}
			else
			{
				OutCommands = null;
				return false;
			}
		}
	}
}
