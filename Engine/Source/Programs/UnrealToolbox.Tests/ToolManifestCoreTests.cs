// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolManifestCoreTests
	{
		[Fact]
		public void SchemaDescribesGenericToolExtensionFields()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			stream.Position = 0;

			using JsonDocument document = JsonDocument.Parse(stream);
			JsonElement extensionProperties = document.RootElement
				.GetProperty("$defs")
				.GetProperty("toolExtension")
				.GetProperty("properties");

			Assert.True(extensionProperties.TryGetProperty("host", out _));
			Assert.True(extensionProperties.TryGetProperty("kind", out _));
			Assert.True(extensionProperties.TryGetProperty("id", out _));
			Assert.True(extensionProperties.TryGetProperty("parameters", out _));
		}

		[Fact]
		public void SchemaScopesWorkspaceGenerationToOneRunCommand()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			stream.Position = 0;

			using JsonDocument document = JsonDocument.Parse(stream);
			JsonElement runCommand = document.RootElement.GetProperty("properties").GetProperty("runCommand");
			JsonElement runCommandOptions = runCommand.GetProperty("oneOf");
			Assert.Equal(3, runCommandOptions.GetArrayLength());
			Assert.Equal("#/$defs/workspaceToolCommand", runCommandOptions[0].GetProperty("$ref").GetString());
			Assert.Equal("array", runCommandOptions[1].GetProperty("type").GetString());
			Assert.Equal(1, runCommandOptions[1].GetProperty("minItems").GetInt32());
			Assert.Equal(1, runCommandOptions[1].GetProperty("maxItems").GetInt32());
			Assert.Equal("#/$defs/workspaceToolCommand", runCommandOptions[1].GetProperty("items").GetProperty("$ref").GetString());
			Assert.Equal("array", runCommandOptions[2].GetProperty("type").GetString());
			Assert.Equal(2, runCommandOptions[2].GetProperty("minItems").GetInt32());
			Assert.Equal("#/$defs/launchProfile", runCommandOptions[2].GetProperty("items").GetProperty("$ref").GetString());

			JsonElement commandDefinition = document.RootElement.GetProperty("$defs").GetProperty("toolCommand");
			JsonElement commandProperties = commandDefinition.GetProperty("properties");
			Assert.False(commandProperties.TryGetProperty("name", out _));
			Assert.True(commandProperties.TryGetProperty("workingDirectory", out _));
			Assert.False(commandProperties.TryGetProperty("workspaceTool", out _));
			Assert.False(commandProperties.TryGetProperty("requiredProjectPaths", out _));

			JsonElement workspaceCommandDefinition = document.RootElement.GetProperty("$defs").GetProperty("workspaceToolCommand");
			JsonElement workspaceCommandProperties = workspaceCommandDefinition.GetProperty("properties");
			Assert.Contains("WorkspaceTool", workspaceCommandProperties.GetProperty("name").GetProperty("description").GetString());
			Assert.Contains("project-context properties", workspaceCommandProperties.GetProperty("arguments").GetProperty("description").GetString());
			Assert.Contains("project-context properties", workspaceCommandProperties.GetProperty("workingDirectory").GetProperty("description").GetString());
			Assert.True(workspaceCommandProperties.TryGetProperty("workspaceTool", out _));
			Assert.True(workspaceCommandProperties.TryGetProperty("requiredProjectPaths", out JsonElement requiredProjectPaths));
			Assert.True(workspaceCommandProperties.GetProperty("fileName").TryGetProperty("minLength", out JsonElement fileNameMinLength));
			Assert.Equal(1, fileNameMinLength.GetInt32());
			string requiredProjectPathPattern = requiredProjectPaths.GetProperty("items").GetProperty("pattern").GetString()!;
			Assert.Matches(requiredProjectPathPattern, "Config/ToolConfig.json");
			Assert.DoesNotMatch(requiredProjectPathPattern, "../outside.txt");
			Assert.DoesNotMatch(requiredProjectPathPattern, "Config/../outside.txt");
			Assert.DoesNotMatch(requiredProjectPathPattern, "D:/Game/Config/ToolConfig.json");
			Assert.DoesNotMatch(requiredProjectPathPattern, "/Game/Config/ToolConfig.json");
			Assert.DoesNotMatch(requiredProjectPathPattern, @"Build\LauncherTool");
			Assert.DoesNotMatch(requiredProjectPathPattern, "Config/.. /outside.txt");
			Assert.DoesNotMatch(requiredProjectPathPattern, "...");
			Assert.DoesNotMatch(requiredProjectPathPattern, "....");
			Assert.DoesNotMatch(requiredProjectPathPattern, "... ");
			Assert.DoesNotMatch(requiredProjectPathPattern, "Config/.../outside.txt");
			Assert.DoesNotMatch(requiredProjectPathPattern, "Config/... /outside.txt");
			JsonElement requiredProjectPathsDependency = workspaceCommandDefinition.GetProperty("dependentSchemas").GetProperty("requiredProjectPaths");
			Assert.True(requiredProjectPathsDependency.GetProperty("properties").GetProperty("workspaceTool").GetProperty("const").GetBoolean());
			Assert.Contains(requiredProjectPathsDependency.GetProperty("required").EnumerateArray(), item => item.GetString() == "workspaceTool");

			JsonElement profileProperties = document.RootElement.GetProperty("$defs").GetProperty("launchProfile").GetProperty("properties");
			Assert.DoesNotContain("WorkspaceTool", profileProperties.GetProperty("name").GetProperty("description").GetString());
			Assert.Contains("not supported", profileProperties.GetProperty("fileName").GetProperty("description").GetString());
			Assert.False(profileProperties.TryGetProperty("workspaceTool", out _));
			Assert.False(profileProperties.TryGetProperty("requiredProjectPaths", out _));

			JsonElement manifestProperties = document.RootElement.GetProperty("properties");
			Assert.Equal("#/$defs/toolCommand", manifestProperties.GetProperty("installCommand").GetProperty("$ref").GetString());
			Assert.Equal("#/$defs/toolCommand", manifestProperties.GetProperty("uninstallCommand").GetProperty("$ref").GetString());
		}

		[Fact]
		public void JsonRoundTripsGenericToolExtension()
		{
			ToolConfig source = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "sampleHost",
						Kind = "package",
						Id = "sample-extension",
						Parameters = new Dictionary<string, string>
						{
							["channel"] = "stable",
						},
					},
				},
			};

			byte[] json = JsonSerializer.SerializeToUtf8Bytes(source, ToolManifestJson.SerializerOptions);
			ToolConfig result = JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions)!;

			ToolExtensionConfig extension = Assert.Single(result.ToolExtensions!);
			Assert.Equal("sampleHost", extension.Host);
			Assert.Equal("package", extension.Kind);
			Assert.Equal("sample-extension", extension.Id);
			Assert.Equal("stable", extension.Parameters!["channel"]);
		}

		[Fact]
		public void JsonLoadsSingleRunCommandForBackwardCompatibility()
		{
			const string Json = """
				{
				  "runCommand": {
				    "fileName": "SampleTool.exe",
				    "arguments": ["--sample"]
				  }
				}
				""";

			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions)!;

			Assert.NotNull(config.RunCommand);
			Assert.Equal("SampleTool.exe", config.RunCommand!.FileName);
			Assert.Equal(new[] { "--sample" }, config.RunCommand.Arguments);
			Assert.Null(config.RunCommand.Children);
		}

		[Fact]
		public void JsonRoundTripsLaunchProfileArray()
		{
			ToolConfig source = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					FileName = String.Empty,
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "First", FileName = "SampleTool.exe" },
						new ToolCommand
						{
							Name = "Second",
							FileName = "SecondTool.exe",
							WorkingDirectory = "SecondDirectory"
						}
					}
				}
			};

			byte[] json = JsonSerializer.SerializeToUtf8Bytes(source, ToolManifestJson.SerializerOptions);
			ToolConfig result = JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions)!;

			Assert.NotNull(result.RunCommand?.Children);
			Assert.Collection(
				result.RunCommand!.Children!,
				profile => Assert.Equal("First", profile.Name),
				profile =>
				{
					Assert.Equal("Second", profile.Name);
					Assert.Equal("SecondDirectory", profile.WorkingDirectory);
					Assert.False(profile.WorkspaceTool);
				});
		}

		[Fact]
		public void EmptyProfileContainerHasNoRunnableProfiles()
		{
			ToolCommand command = new ToolCommand
			{
				Children = new List<ToolCommand>()
			};

			Assert.Empty(command.GetProfiles());
		}

		[Fact]
		public void JsonRejectsEmptyProfileContainerDuringWrite()
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>()
				}
			};

			Assert.Throws<JsonException>(() => JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions));
		}

		[Fact]
		public void JsonLoadsSingleWorkspaceRunCommandArrayForCompatibility()
		{
			const string Json = """
				{
				  "runCommand": [
				    {
				      "workspaceTool": true,
				      "name": "$(ProjectFile)",
				      "fileName": "LauncherTool.exe",
				      "arguments": ["$(ProjectFile)"]
				    }
				  ]
				}
				""";

			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions)!;

			Assert.NotNull(config.RunCommand);
			Assert.True(config.RunCommand!.WorkspaceTool);
			Assert.Null(config.RunCommand.Children);
			Assert.Equal("LauncherTool.exe", config.RunCommand.FileName);
		}

		[Fact]
		public void JsonRoundTripsRequiredProjectPaths()
		{
			ToolConfig source = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					RequiredProjectPaths = new List<string> { "Build/LauncherTool", "Config/LaunchIt.json" },
					FileName = "LauncherTool.exe"
				}
			};

			byte[] json = JsonSerializer.SerializeToUtf8Bytes(source, ToolManifestJson.SerializerOptions);
			ToolConfig result = JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions)!;

			Assert.Equal(new[] { "Build/LauncherTool", "Config/LaunchIt.json" }, result.RunCommand?.RequiredProjectPaths);
		}

		[Fact]
		public void JsonRejectsRequiredProjectPathsWithoutWorkspaceTool()
		{
			const string Json = """
				{
				  "runCommand": {
				    "fileName": "LauncherTool.exe",
				    "requiredProjectPaths": ["Build/LauncherTool"]
				  }
				}
				""";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions));
		}

		[Theory]
		[InlineData("null")]
		[InlineData("[null]")]
		[InlineData("[\"\"]")]
		public void JsonRejectsInvalidRequiredProjectPaths(string requiredProjectPaths)
		{
			string json = $$"""
				{
				  "runCommand": {
				    "workspaceTool": true,
				    "fileName": "LauncherTool.exe",
				    "requiredProjectPaths": {{requiredProjectPaths}}
				  }
				}
				""";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions));
		}

		[Fact]
		public void JsonRejectsRequiredProjectPathsWithoutWorkspaceToolDuringWrite()
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					FileName = "LauncherTool.exe",
					RequiredProjectPaths = new List<string> { "Build/LauncherTool" }
				}
			};

			Assert.Throws<JsonException>(() => JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions));
		}

		[Fact]
		public void JsonRejectsInvalidRequiredProjectPathsDuringWrite()
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					FileName = "LauncherTool.exe",
					RequiredProjectPaths = new List<string> { " " }
				}
			};

			Assert.Throws<JsonException>(() => JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions));
		}

		[Fact]
		public void JsonRejectsWorkspaceToolInsideMultipleProfileArray()
		{
			const string Json = """
				{
				  "runCommand": [
				    {
				      "name": "Default",
				      "fileName": "LauncherTool.exe"
				    },
				    {
				      "name": "Workspace",
				      "workspaceTool": true,
				      "fileName": "LauncherTool.exe",
				      "arguments": ["$(ProjectFile)"]
				    }
				  ]
				}
				""";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions));
		}

		[Fact]
		public void JsonRejectsWorkspaceToolInsideMultipleProfileArrayDuringWrite()
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "Default", FileName = "LauncherTool.exe" },
						new ToolCommand { Name = "Workspace", FileName = "LauncherTool.exe", WorkspaceTool = true }
					}
				}
			};

			Assert.Throws<JsonException>(() => JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions));
		}

		[Theory]
		[InlineData("name")]
		[InlineData("fileName")]
		[InlineData("arguments")]
		[InlineData("workingDirectory")]
		[InlineData("workspaceTool")]
		[InlineData("requiredProjectPaths")]
		public void JsonRejectsConflictingLeafFieldsOnProfileContainerDuringWrite(string field)
		{
			ToolCommand container = new ToolCommand
			{
				FileName = String.Empty,
				Children = new List<ToolCommand>
				{
					new ToolCommand { Name = "First", FileName = "First.exe" },
					new ToolCommand { Name = "Second", FileName = "Second.exe" }
				}
			};
			switch (field)
			{
				case "name":
					container.Name = "Container";
					break;
				case "fileName":
					container.FileName = "Container.exe";
					break;
				case "arguments":
					container.Arguments = new List<string>();
					break;
				case "workingDirectory":
					container.WorkingDirectory = "Container";
					break;
				case "workspaceTool":
					container.WorkspaceTool = true;
					break;
				case "requiredProjectPaths":
					container.RequiredProjectPaths = new List<string>();
					break;
			}
			ToolConfig config = new ToolConfig { RunCommand = container };

			Assert.Throws<JsonException>(() => JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions));
		}

		[Fact]
		public void JsonRejectsRequiredProjectPathsInsideMultipleProfileArray()
		{
			const string Json = """
				{
				  "runCommand": [
					{
					  "name": "Restricted",
					  "workspaceTool": true,
					  "fileName": "LauncherTool.exe",
				      "requiredProjectPaths": ["Build/LauncherTool"]
				    },
				    {
				      "name": "Default",
				      "fileName": "LauncherTool.exe"
				    }
				  ]
				}
				""";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions));
		}

		[Fact]
		public void JsonRejectsUnsupportedChildrenProperty()
		{
			const string Json = """
				{
				  "runCommand": [
				    {
				      "name": "Nested",
				      "children": [
				        {
				          "workspaceTool": true,
				          "fileName": "LauncherTool.exe"
				        }
				      ]
				    },
				    {
				      "name": "Default",
				      "fileName": "LauncherTool.exe"
				    }
				  ]
				}
				""";

			JsonException exception = Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions));
			Assert.Contains("Unknown ToolCommand property 'children'", exception.Message);
		}

		[Theory]
		[InlineData("[]")]
		[InlineData("[null]")]
		public void JsonRejectsInvalidLaunchProfileArrays(string runCommand)
		{
			string json = $$"""
				{
				  "runCommand": {{runCommand}}
				}
				""";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions));
		}

		[Fact]
		public void JsonRejectsUnknownToolExtensionProperties()
		{
			const string Json = """
				{
				  "toolExtensions": [
				    {
				      "host": "sampleHost",
				      "kind": "package",
				      "id": "sample-extension",
				      "unexpected": true
				    }
				  ]
				}
				""";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions));
		}

		[Fact]
		public void JsonRejectsUnknownRunCommandProperties()
		{
			const string Json = """
				{
				  "runCommand": {
				    "fileName": "SampleTool.exe",
				    "unexpected": true
				  }
				}
				""";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions));
		}

		[Fact]
		public void JsonRejectsNestedLaunchProfileContainersDuringWrite()
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand
						{
							Name = "Nested",
							Children = new List<ToolCommand>
							{
								new ToolCommand { Name = "Child", FileName = "Child.exe" }
							}
						},
						new ToolCommand { Name = "Default", FileName = "Default.exe" }
					}
				}
			};

			Assert.Throws<JsonException>(() => JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions));
		}

		[Fact]
		public void JsonRejectsNullLaunchProfileDuringWrite()
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "First", FileName = "First.exe" },
						null!
					}
				}
			};

			Assert.Throws<JsonException>(() => JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions));
		}

		[Theory]
		[InlineData("""{"runCommand":{"name":true}}""")]
		[InlineData("""{"runCommand":{"fileName":123}}""")]
		[InlineData("""{"runCommand":{"workingDirectory":[]}}""")]
		[InlineData("""{"runCommand":{"workspaceTool":"true"}}""")]
		public void JsonWrongTypedLaunchPropertiesFailAsParseErrors(string json)
		{
			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions));
		}

		[Theory]
		[InlineData("name")]
		[InlineData("fileName")]
		[InlineData("workingDirectory")]
		public void JsonRejectsNullLaunchPropertiesExcludedBySchema(string propertyName)
		{
			string json = $"{{\"runCommand\":{{\"{propertyName}\":null}}}}";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions));
		}

		[Fact]
		public void JsonUsesDefaultFileNameWhenPropertyIsOmitted()
		{
			const string Json = """{"runCommand":{"arguments":["echo sample"]}}""";

			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions)!;

			Assert.Equal("cmd.exe", config.RunCommand?.FileName);
		}

		[Fact]
		public void JsonRejectsEmptyFileName()
		{
			const string Json = """{"runCommand":{"fileName":""}}""";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions));
		}

		[Fact]
		public void JsonRejectsEmptyFileNameDuringWrite()
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand { FileName = String.Empty }
			};

			Assert.Throws<JsonException>(() => JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions));
		}

		[Fact]
		public void DirectToolCommandConverterWrongTypedFileNameFailsAsParseError()
		{
			Assert.Throws<JsonException>(() => ReadToolCommandDirectly("""{"fileName":123}"""));
		}

		static ToolCommand? ReadToolCommandDirectly(string json)
		{
			Utf8JsonReader reader = new Utf8JsonReader(System.Text.Encoding.UTF8.GetBytes(json));
			Assert.True(reader.Read());
			System.Text.Json.Serialization.JsonConverter<ToolCommand?> converter =
				(System.Text.Json.Serialization.JsonConverter<ToolCommand?>)ToolManifestJson.DeserializerOptions.GetConverter(typeof(ToolCommand));
			return converter.Read(ref reader, typeof(ToolCommand), ToolManifestJson.DeserializerOptions);
		}

		[Fact]
		public void JsonRejectsNullCommandArguments()
		{
			const string Json = """
				{
				  "runCommand": {
				    "fileName": "LauncherTool.exe",
				    "arguments": [null]
				  }
				}
				""";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions));
		}

		[Fact]
		public void JsonRejectsNullCommandArgumentsDuringWrite()
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { null! }
				}
			};

			Assert.Throws<JsonException>(() => JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions));
		}

		[Theory]
		[InlineData("""{"installCommand":{"name":"Profile"}}""")]
		[InlineData("""{"uninstallCommand":{"children":[]}}""")]
		[InlineData("""{"popupMenu":{"label":"Action","command":{"workspaceTool":true}}}""")]
		[InlineData("""{"popupMenu":{"label":"Action","command":{"requiredProjectPaths":[]}}}""")]
		public void JsonRejectsLaunchProfilePropertiesOnNonLaunchCommands(string json)
		{
			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions));
		}
	}
}
