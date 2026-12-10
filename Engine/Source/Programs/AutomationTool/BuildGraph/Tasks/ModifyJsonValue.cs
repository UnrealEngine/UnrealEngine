// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using JsonObject = System.Text.Json.Nodes.JsonObject;

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a ModifyJsonValue task
	/// </summary>
	public class ModifyJsonValueParameters
	{
		/// <summary>
		/// json file paths which will be modified
		/// </summary>
		[TaskParameter(ValidationType = TaskParameterValidationType.FileSpec)]
		public string Files { get; set; }

		/// <summary>
		/// json key path to find in each file
		/// </summary>
		[TaskParameter(ValidationType = TaskParameterValidationType.Default)]
		public string KeyPath { get; set; }

		/// <summary>
		/// new value to apply
		/// </summary>
		[TaskParameter(ValidationType = TaskParameterValidationType.Default)]
		public int NewValue { get; set; }
	}

	/// <summary>
	/// Modifies json files by setting a value specified in the key path
	/// </summary>
	[TaskElement("ModifyJsonValue", typeof(ModifyJsonValueParameters))]
	public class ModifyJsonValue : BgTaskImpl
	{
		readonly ModifyJsonValueParameters _parameters;

		/// <summary>
		/// Create a new ModifyJsonValue.
		/// </summary>
		/// <param name="parameters">Parameters for this task.</param>
		public ModifyJsonValue(ModifyJsonValueParameters parameters)
		{
			_parameters = parameters;
		}

		/// <summary>
		/// Placeholder comment
		/// </summary>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			string[] keys = _parameters.KeyPath.Split('.');
			if (keys.Length == 0)
			{
				return;
			}
			HashSet<FileReference> files = ResolveFilespec(Unreal.RootDirectory, _parameters.Files, tagNameToFileSet);

			// The files this rewrites are hand-edited as well as generated, so tolerate a trailing comma.
			JsonDocumentOptions parseOptions = new() { AllowTrailingCommas = true };

			foreach (string jsonFile in files.Select(f => f.FullName))
			{
				string oldContents = await File.ReadAllTextAsync(jsonFile);
				if (JsonNode.Parse(oldContents, nodeOptions: null, documentOptions: parseOptions) is not JsonObject rootObject)
				{
					throw new AutomationException("ModifyJsonValue: \"{0}\" does not have a json object at its root.", jsonFile);
				}

				JsonObject currentObject = rootObject;
				for (int i = 0; i < keys.Length - 1; i++)
				{
					// Tested with ContainsKey rather than the indexer, which returns null both for an absent key
					// and for one explicitly set to null, so we differentiate the two.
					if (!currentObject.ContainsKey(keys[i]))
					{
						JsonObject newObject = new();
						currentObject[keys[i]] = newObject;
						currentObject = newObject;
						continue;
					}

					if (currentObject[keys[i]] is not JsonObject childObject)
					{
						throw new AutomationException("ModifyJsonValue: \"{0}\" has a non-object value at \"{1}\", so \"{2}\" cannot be set beneath it.", jsonFile, string.Join('.', keys.Take(i + 1)), _parameters.KeyPath);
					}

					currentObject = childObject;
				}

				currentObject[keys[^1]] = _parameters.NewValue;

				string newContents = rootObject.ToJsonString(new JsonSerializerOptions { WriteIndented = true });
				await File.WriteAllTextAsync(jsonFile, newContents, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));

				Logger.LogInformation("ModifyJsonValue: Updated contents of \"{JsonFile}\".", jsonFile);
			}
		}

		/// <summary>
		/// Placeholder comment
		/// </summary>
		public override void Write(XmlWriter writer)
		{
			Write(writer, _parameters);
		}

		/// <summary>
		/// Placeholder comment
		/// </summary>
		public override IEnumerable<string> FindConsumedTagNames()
		{
			foreach (string tagName in FindTagNamesFromFilespec(_parameters.Files))
			{
				yield return tagName;
			}
		}

		/// <summary>
		/// Placeholder comment
		/// </summary>
		public override IEnumerable<string> FindProducedTagNames()
		{
			yield break;
		}
	}
}
