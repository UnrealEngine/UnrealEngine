// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using System.Text.Json.Serialization;

namespace UnrealToolbox
{
	/// <summary>
	/// JSON converter that handles both single ToolCommand object and array of ToolCommand objects.
	/// Supports backward compatibility with existing Toolbox.json files.
	/// </summary>
	/// <remarks>
	/// Old format (single object) - STILL SUPPORTED:
	/// { "runCommand": { "fileName": "Tool.exe", "arguments": [...] } }
	///
	/// New format (array of profiles):
	/// { "runCommand": [
	///     { "name": "Profile 1", "fileName": "Tool.exe", "arguments": [...] },
	///     { "name": "Profile 2", "fileName": "Tool.exe", "arguments": [...] }
	///   ]
	/// }
	/// </remarks>
	public class ToolCommandOrArrayConverter : JsonConverter<ToolCommand?>
	{
		const string MultipleWorkspaceProfilesError = "A runCommand profile array can include at most one workspaceTool entry.";

		/// <inheritdoc/>
		public override ToolCommand? Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
		{
			if (reader.TokenType == JsonTokenType.Null)
			{
				return null;
			}

			if (reader.TokenType == JsonTokenType.StartArray)
			{
				// New format: array of profiles
				List<ToolCommand> profiles = new List<ToolCommand>();

				while (reader.Read())
				{
					if (reader.TokenType == JsonTokenType.EndArray)
					{
						break;
					}

					if (reader.TokenType != JsonTokenType.StartObject)
					{
						throw new JsonException("Launch profile array entries must be objects.");
					}

					ToolCommand? profile = ReadToolCommand(ref reader, options);
					profiles.Add(profile!);
				}

				if (profiles.Count == 0)
				{
					throw new JsonException("Launch profile arrays must contain at least one command.");
				}

				if (profiles.Count == 1)
				{
					// Single profile in array - treat as the command itself
					return profiles[0];
				}

				if (profiles.Count(profile => profile.WorkspaceTool) > 1)
				{
					throw new JsonException(MultipleWorkspaceProfilesError);
				}

				// Multiple profiles - wrap in parent ToolCommand with Children
				return new ToolCommand
				{
					Name = null,
					FileName = String.Empty, // Not used when Children is set
					Children = profiles
				};
			}

			if (reader.TokenType == JsonTokenType.StartObject)
			{
				// Old format: single object
				return ReadToolCommand(ref reader, options);
			}

			throw new JsonException($"Unexpected token type {reader.TokenType} when parsing ToolCommand");
		}

		/// <inheritdoc/>
		public override void Write(Utf8JsonWriter writer, ToolCommand? value, JsonSerializerOptions options)
		{
			if (value == null)
			{
				writer.WriteNullValue();
				return;
			}

			// If the command has children, write as array
			if (value.Children != null)
			{
				if (value.Children.Count == 0)
				{
					throw new JsonException("Launch profile containers must contain at least one command.");
				}

				if (value.Name != null
					|| (!String.IsNullOrEmpty(value.FileName) && !String.Equals(value.FileName, "cmd.exe", StringComparison.OrdinalIgnoreCase))
					|| value.Arguments != null
					|| value.WorkingDirectory != null
					|| value.LaunchHelper != null
					|| value.WorkspaceTool
					|| value.RequiredProjectPaths != null)
				{
					throw new JsonException("Launch profile containers cannot define leaf command properties.");
				}

				if (value.Children.Any(profile => profile == null))
				{
					throw new JsonException("Launch profile array entries must be objects.");
				}
				if (value.Children.Count(profile => profile.WorkspaceTool) > 1)
				{
					throw new JsonException(MultipleWorkspaceProfilesError);
				}
				if (value.Children.Any(profile => profile.RequiredProjectPaths != null && !profile.WorkspaceTool))
				{
					throw new JsonException("requiredProjectPaths requires workspaceTool to be true.");
				}
				if (value.Children.Any(profile => profile.Children != null))
				{
					throw new JsonException("Nested launch profile containers are not supported.");
				}

				writer.WriteStartArray();
				foreach (ToolCommand child in value.Children)
				{
					WriteToolCommand(writer, child, options);
				}
				writer.WriteEndArray();
			}
			else
			{
				// Single command - write as object
				WriteToolCommand(writer, value, options);
			}
		}

		internal static ToolCommand? ReadToolCommand(ref Utf8JsonReader reader, JsonSerializerOptions options, bool allowProfileProperties = true)
		{
			if (reader.TokenType != JsonTokenType.StartObject)
			{
				return null;
			}

			ToolCommand command = new ToolCommand();

			while (reader.Read())
			{
				if (reader.TokenType == JsonTokenType.EndObject)
				{
					break;
				}

				if (reader.TokenType != JsonTokenType.PropertyName)
				{
					continue;
				}

				string propertyName = reader.GetString() ?? String.Empty;
				reader.Read();

				// Case-insensitive property matching
				if (allowProfileProperties && String.Equals(propertyName, "name", StringComparison.OrdinalIgnoreCase))
				{
					if (reader.TokenType != JsonTokenType.String)
					{
						throw new JsonException("name must be a string.");
					}
					command.Name = reader.GetString();
				}
				else if (String.Equals(propertyName, "fileName", StringComparison.OrdinalIgnoreCase))
				{
					if (reader.TokenType != JsonTokenType.String)
					{
						throw new JsonException("fileName must be a string.");
					}
					string fileName = reader.GetString()!;
					if (String.IsNullOrWhiteSpace(fileName))
					{
						throw new JsonException("fileName must be non-empty.");
					}
					command.FileName = fileName;
				}
				else if (String.Equals(propertyName, "arguments", StringComparison.OrdinalIgnoreCase))
				{
					List<string>? arguments = JsonSerializer.Deserialize<List<string>>(ref reader, options);
					if (arguments?.Any(argument => argument == null) == true)
					{
						throw new JsonException("arguments entries must be strings.");
					}
					command.Arguments = arguments;
				}
				else if (String.Equals(propertyName, "workingDirectory", StringComparison.OrdinalIgnoreCase))
				{
					if (reader.TokenType != JsonTokenType.String)
					{
						throw new JsonException("workingDirectory must be a string.");
					}
					command.WorkingDirectory = reader.GetString();
				}
				else if (String.Equals(propertyName, "launchHelper", StringComparison.OrdinalIgnoreCase))
				{
					if (!allowProfileProperties || reader.TokenType != JsonTokenType.String || reader.GetString() != "terminal")
					{
						throw new JsonException("launchHelper must be 'terminal' and is only supported on runCommand leaves.");
					}
					command.LaunchHelper = reader.GetString();
				}
				else if (allowProfileProperties && String.Equals(propertyName, "workspaceTool", StringComparison.OrdinalIgnoreCase))
				{
					if (reader.TokenType != JsonTokenType.True && reader.TokenType != JsonTokenType.False)
					{
						throw new JsonException("workspaceTool must be a boolean.");
					}
					command.WorkspaceTool = reader.GetBoolean();
				}
				else if (allowProfileProperties && String.Equals(propertyName, "requiredProjectPaths", StringComparison.OrdinalIgnoreCase))
				{
					List<string>? requiredProjectPaths = JsonSerializer.Deserialize<List<string>>(ref reader, options);
					if (requiredProjectPaths == null || requiredProjectPaths.Any(String.IsNullOrWhiteSpace))
					{
						throw new JsonException("requiredProjectPaths entries must be non-empty strings.");
					}
					command.RequiredProjectPaths = requiredProjectPaths;
				}
				else
				{
					if (options.UnmappedMemberHandling == JsonUnmappedMemberHandling.Disallow)
					{
						throw new JsonException($"Unknown ToolCommand property '{propertyName}'.");
					}
					reader.Skip();
				}
			}

			if (command.RequiredProjectPaths != null && !command.WorkspaceTool)
			{
				throw new JsonException("requiredProjectPaths requires workspaceTool to be true.");
			}

			return command;
		}

		internal static void WriteToolCommand(Utf8JsonWriter writer, ToolCommand command, JsonSerializerOptions options, bool allowProfileProperties = true)
		{
			if (command.LaunchHelper != null && (!allowProfileProperties || command.Children != null || command.LaunchHelper != "terminal"))
			{
				throw new JsonException("launchHelper must be 'terminal' and is only supported on runCommand leaves.");
			}
			if (!allowProfileProperties
				&& (command.Name != null
					|| command.Children != null
					|| command.WorkspaceTool
					|| command.RequiredProjectPaths != null))
			{
				throw new JsonException("Launch profile properties are only supported on runCommand.");
			}
			if (String.IsNullOrWhiteSpace(command.FileName))
			{
				throw new JsonException("fileName must be non-empty.");
			}

			writer.WriteStartObject();

			if (allowProfileProperties && !String.IsNullOrEmpty(command.Name))
			{
				writer.WriteString("name", command.Name);
			}

			if (!String.Equals(command.FileName, "cmd.exe", StringComparison.OrdinalIgnoreCase) &&
				!String.IsNullOrEmpty(command.FileName))
			{
				writer.WriteString("fileName", command.FileName);
			}

			if (command.Arguments != null && command.Arguments.Count > 0)
			{
				if (command.Arguments.Any(argument => argument == null))
				{
					throw new JsonException("arguments entries must be strings.");
				}
				writer.WritePropertyName("arguments");
				JsonSerializer.Serialize(writer, command.Arguments, options);
			}

			if (!String.IsNullOrEmpty(command.WorkingDirectory))
			{
				writer.WriteString("workingDirectory", command.WorkingDirectory);
			}

			if (command.LaunchHelper != null)
			{
				writer.WriteString("launchHelper", command.LaunchHelper);
			}

			if (allowProfileProperties && command.WorkspaceTool)
			{
				writer.WriteBoolean("workspaceTool", true);
			}

			if (allowProfileProperties && command.RequiredProjectPaths != null && command.RequiredProjectPaths.Count > 0)
			{
				if (!command.WorkspaceTool)
				{
					throw new JsonException("requiredProjectPaths requires workspaceTool to be true.");
				}
				if (command.RequiredProjectPaths.Any(String.IsNullOrWhiteSpace))
				{
					throw new JsonException("requiredProjectPaths entries must be non-empty strings.");
				}
				writer.WritePropertyName("requiredProjectPaths");
				JsonSerializer.Serialize(writer, command.RequiredProjectPaths, options);
			}

			writer.WriteEndObject();
		}
	}
}
