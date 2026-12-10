// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.RegularExpressions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolLauncherManifestTests
	{
		[Fact]
		public void DeclarativeLaunchersRoundTripWithoutChangingLegacyManifestDefaults()
		{
			const string Manifest = """{"launchers":{"gui":{"command":{"fileName":"App.exe","arguments":["","two words"]},"commandAlias":"app","startMenuName":"Tool \u5de5\u5177","startup":true}},"postInstallCommand":{"fileName":"Setup.exe","arguments":["migrate"]}}""";
			ToolConfig config = Assert.IsType<ToolConfig>(JsonSerializer.Deserialize<ToolConfig>(Manifest, ToolManifestJson.RuntimeDeserializerOptions));
			Assert.True(ToolManifestValidator.Validate(config, null).IsValid);
			ToolConfig restored = Assert.IsType<ToolConfig>(JsonSerializer.Deserialize<ToolConfig>(JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions), ToolManifestJson.RuntimeDeserializerOptions));
			Assert.Equal(new[] { "", "two words" }, restored.Launchers!["gui"].Command.Arguments);
			Assert.Equal("migrate", Assert.Single(restored.PostInstallCommand!.Arguments!));
			ToolConfig legacy = Assert.IsType<ToolConfig>(JsonSerializer.Deserialize<ToolConfig>("""{"runCommand":{"fileName":"Legacy.exe"}}""", ToolManifestJson.RuntimeDeserializerOptions));
			Assert.Null(legacy.Launchers);
			Assert.Null(legacy.PostInstallCommand);
			Assert.True(ToolManifestValidator.Validate(legacy, null).IsValid);
		}

		[Theory]
		[InlineData("""{"launchers":{"gui":{}}}""")]
		[InlineData("""{"launchers":{"gui":{"command":[]}}}""")]
		[InlineData("""{"launchers":{"gui":{"command":{"fileName":"App.exe","launchHelper":"terminal"}}}}""")]
		[InlineData("""{"launchers":{"gui":{"command":{"workspaceTool":true}}}}""")]
		public void NewLauncherCommandsRejectMissingAndProfileShapedDeclarations(string json)
		{
			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.RuntimeDeserializerOptions));
		}

		[Theory]
		[InlineData("gui", "app", "Tool", true)]
		[InlineData("../gui", "app", "Tool", false)]
		[InlineData("gui", "CON", "Tool", false)]
		[InlineData("gui", "app", "../Tool", false)]
		[InlineData("gui", "app", "Tool.", false)]
		[InlineData("gui", "app", "CON .exe", false)]
		[InlineData("gui", "app", "COM\u00b9", false)]
		[InlineData("gui", "app", "Tool \u5de5\u5177", true)]
		public void NamesUsePortableIdsAndSafeUnicodeShortcutNames(string id, string alias, string menu, bool valid)
		{
			ToolConfig config = new ToolConfig
			{
				Launchers = new Dictionary<string, ToolLauncher> { [id] = new ToolLauncher { CommandAlias = alias, StartMenuName = menu } },
			};
			Assert.Equal(valid, ToolManifestValidator.Validate(config, null).IsValid);
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			using JsonDocument schema = JsonDocument.Parse(stream.ToArray());
			string idPattern = schema.RootElement.GetProperty("properties").GetProperty("launchers").GetProperty("propertyNames").GetProperty("pattern").GetString()!;
			JsonElement properties = schema.RootElement.GetProperty("$defs").GetProperty("launcher").GetProperty("properties");
			string aliasPattern = properties.GetProperty("commandAlias").GetProperty("pattern").GetString()!;
			string menuPattern = properties.GetProperty("startMenuName").GetProperty("pattern").GetString()!;
			Assert.Equal(valid, Regex.IsMatch(id, idPattern) && Regex.IsMatch(alias, aliasPattern) && Regex.IsMatch(menu, menuPattern));
		}

		[Fact]
		public void WindowsRegistrationCollisionsAndNonArchiveOwnershipAreRejected()
		{
			ToolConfig duplicate = new ToolConfig
			{
				Launchers = new Dictionary<string, ToolLauncher>
				{
					["gui"] = new ToolLauncher { CommandAlias = "app", StartMenuName = "Tool" },
					["GUI"] = new ToolLauncher { CommandAlias = "APP", StartMenuName = "TOOL" },
				},
			};
			ToolManifestValidationResult result = ToolManifestValidator.Validate(duplicate, null);
			Assert.Contains(result.Issues, issue => issue.Path == "launchers.GUI");
			Assert.Contains(result.Issues, issue => issue.Path == "launchers.GUI.commandAlias");
			Assert.Contains(result.Issues, issue => issue.Path == "launchers.GUI.startMenuName");
			foreach (bool toolOwned in new[] { false, true })
			{
				ToolConfig config = new ToolConfig
				{
					LifecycleOwner = toolOwned ? "tool" : null,
					Installer = toolOwned ? null : new ToolInstallerConfig(),
					PostInstallCommand = new ToolCommand(),
					Launchers = new Dictionary<string, ToolLauncher> { ["gui"] = new ToolLauncher() },
				};
				ToolManifestValidationResult invalid = ToolManifestValidator.Validate(config, null);
				Assert.Contains(invalid.Issues, issue => issue.Path == "postInstallCommand");
				Assert.Contains(invalid.Issues, issue => issue.Path == "launchers");
			}
		}

		[Fact]
		public void ProgrammaticProfileCommandsCannotBecomeStableLaunchersOrPostInstallHooks()
		{
			ToolConfig config = new ToolConfig
			{
				Launchers = new Dictionary<string, ToolLauncher> { ["gui"] = new ToolLauncher { Command = new ToolCommand { WorkspaceTool = true } } },
				PostInstallCommand = new ToolCommand { Children = new List<ToolCommand> { new ToolCommand() } },
			};
			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, null);
			Assert.Contains(result.Issues, issue => issue.Path == "launchers.gui.command");
			Assert.Contains(result.Issues, issue => issue.Path == "postInstallCommand");
		}
	}
}
