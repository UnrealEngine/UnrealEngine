// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class TerminalManifestTests
	{
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void HelperRoundTripsOnSingleAndMultipleLaunchLeaves(bool array)
		{
			string leaf = "{\"fileName\":\"native.exe\",\"launchHelper\":\"terminal\"}";
			string json = "{\"runCommand\":" + (array ? "[" + leaf + "," + leaf + "]" : leaf) + "}";
			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions)!;
			Assert.All(config.RunCommand!.GetProfiles(), command => Assert.Equal("terminal", command.LaunchHelper));
			string saved = JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions);
			ToolConfig reloaded = JsonSerializer.Deserialize<ToolConfig>(saved, ToolManifestJson.DeserializerOptions)!;
			Assert.All(reloaded.RunCommand!.GetProfiles(), command => Assert.Equal("terminal", command.LaunchHelper));
			Assert.True(ToolManifestValidator.Validate(reloaded, null).IsValid);
		}

		[Theory]
		[InlineData("null")]
		[InlineData("false")]
		[InlineData("1")]
		[InlineData("\"cli\"")]
		[InlineData("\"Terminal\"")]
		[InlineData("\"\"")]
		public void UnsupportedHelperDeclarationsNeverFallBackToDirectLaunch(string helper)
		{
			string json = "{\"runCommand\":{\"fileName\":\"native.exe\",\"launchHelper\":" + helper + "}}";
			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions));
		}

		[Theory]
		[InlineData("installCommand")]
		[InlineData("updateCommand")]
		[InlineData("uninstallCommand")]
		[InlineData("popupMenu")]
		public void HelpersCannotModifyInstallerOrPopupCommandExecution(string position)
		{
			string leaf = "{\"fileName\":\"native.exe\",\"launchHelper\":\"terminal\"}";
			string json = "{\"" + position + "\":" + (position == "popupMenu" ? "{\"command\":" + leaf + "}" : leaf) + "}";
			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions));
			ToolCommand command = new ToolCommand { LaunchHelper = "terminal" };
			ToolConfig config = new ToolConfig();
			switch (position)
			{
				case "installCommand": config.InstallCommand = command; break;
				case "updateCommand": config.UpdateCommand = command; break;
				case "uninstallCommand": config.UninstallCommand = command; break;
				default: config.PopupMenu = new ToolMenuItem { Children = new List<ToolMenuItem> { new ToolMenuItem { Command = command } } }; break;
			}
			Assert.False(ToolManifestValidator.Validate(config, null).IsValid);
			Assert.Throws<JsonException>(() => JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
		}

		[Fact]
		public void ConstructedContainersAndUnknownHelpersAreRejected()
		{
			ToolConfig config = new ToolConfig { RunCommand = new ToolCommand { LaunchHelper = "terminal", Children = new List<ToolCommand> { new ToolCommand() } } };
			Assert.False(ToolManifestValidator.Validate(config, null).IsValid);
			Assert.Throws<JsonException>(() => JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
			config.RunCommand = new ToolCommand { LaunchHelper = "future-helper" };
			Assert.False(ToolManifestValidator.Validate(config, null).IsValid);
			Assert.Throws<JsonException>(() => JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
			Assert.Throws<InvalidOperationException>(() => config.RunCommand.CreateStartInfo(Path.GetTempPath(), Array.Empty<string>()));
		}

		[Fact]
		public void SchemaRestrictsHelperToLaunchLeaves()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			using JsonDocument schema = JsonDocument.Parse(stream.ToArray());
			JsonElement definitions = schema.RootElement.GetProperty("$defs");
			foreach (string definition in new[] { "workspaceToolCommand", "launchProfile" })
			{
				Assert.Equal("terminal", definitions.GetProperty(definition).GetProperty("properties").GetProperty("launchHelper").GetProperty("const").GetString());
			}
			Assert.False(definitions.GetProperty("toolCommand").GetProperty("properties").TryGetProperty("launchHelper", out _));
		}

		static ToolLaunchProfile Profile(ToolCommand command) => new ToolLaunchProfile
		{
			Name = "Run",
			Id = new ToolLaunchProfileId { DeploymentId = ToolDeploymentId.Parse("000000000000000000000001"), ToolDefinedIndex = 0 },
			Command = command
		};

		[Fact]
		public void LegacyFingerprintRemainsExactButHelperChangesRequireReselection()
		{
			ToolCommand command = new ToolCommand { Name = "Run", FileName = "native.exe", Arguments = new List<string> { "fixed" }, WorkingDirectory = "work" };
			ToolLaunchProfile original = Profile(command);
			ToolLaunchProfileSelection saved = ToolLaunchProfileSelection.FromProfile(original);
			string legacyHash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes("[\"Run\",\"native.exe\",[\"fixed\"],\"work\"]")));
			Assert.Equal(legacyHash, saved.CommandKey);
			command.LaunchHelper = "terminal";
			Assert.Null(saved.Resolve(new[] { original }));
			Assert.NotEqual(legacyHash, ToolLaunchProfileSelection.FromProfile(original).CommandKey);
		}

		[Fact]
		public void HelperOnlyChangesInvalidateWorkspaceSnapshots()
		{
			ToolLaunchProfile direct = Profile(new ToolCommand { FileName = "native.exe" });
			ToolLaunchProfile terminal = direct with { Command = new ToolCommand { FileName = "native.exe", LaunchHelper = "terminal" } };
			MethodInfo compare = typeof(ToolCatalog).GetMethod("WorkspaceProfilesEqual", BindingFlags.NonPublic | BindingFlags.Static)!;
			Assert.False((bool)compare.Invoke(null, new object[] { direct, terminal })!);
		}

		[Fact]
		public void WorkspaceGenerationCopiesHelperWithoutChangingContextBasedSelection()
		{
			SourceWorkspaceId workspace = new SourceWorkspaceId { ProviderId = "test", WorkspaceKey = "workspace" };
			ProjectContextId identity = new ProjectContextId { WorkspaceId = workspace, ProjectPath = "Game.uproject" };
			ProjectContext context = new ProjectContext
			{
				Id = identity,
				Workspace = new SourceWorkspace { Id = workspace, RootDirectory = Path.GetTempPath(), DisplayName = "Workspace", Properties = new Dictionary<string, string>() },
				ProjectFile = Path.Combine(Path.GetTempPath(), "Game.uproject"),
				Availability = ProjectContextAvailability.Available,
				Properties = new Dictionary<string, string>()
			};
			ToolCommand template = new ToolCommand { Name = "Run", FileName = "native.exe", WorkspaceTool = true, LaunchHelper = "terminal" };
			WorkspaceToolProfile generated = Assert.Single(new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context }));
			Assert.Equal("terminal", generated.Command.LaunchHelper);
			ToolLaunchProfile profile = Profile(generated.Command) with { Id = new ToolLaunchProfileId { DeploymentId = ToolDeploymentId.Parse("000000000000000000000002"), ProjectContextId = identity } };
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(profile);
			Assert.Equal(identity, selection.ProjectContextId);
			Assert.Null(selection.CommandKey);
		}

		[Fact]
		public void ExistingUshellBatchEntryRemainsUnassisted()
		{
			const string Json = "{\"runCommand\":{\"workspaceTool\":true,\"fileName\":\"ushell.bat\",\"arguments\":[\"--project=$(ProjectFile)\"],\"workingDirectory\":\"$(ProjectDir)\"}}";
			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions)!;
			Assert.Null(config.RunCommand!.LaunchHelper);
			Assert.True(ToolManifestValidator.Validate(config, null).IsValid);
			Assert.DoesNotContain("launchHelper", JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
			config.RunCommand.WorkingDirectory = Path.GetTempPath();
			Assert.Equal("ushell.bat", Path.GetFileName(config.RunCommand.CreateStartInfo(Path.GetTempPath(), Array.Empty<string>()).FileName));
		}
	}
}
