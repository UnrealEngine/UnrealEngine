// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using EpicGames.Core;
using Xunit;
using JsonObject = System.Text.Json.Nodes.JsonObject;

namespace UnrealToolbox.Tests
{
	public partial class ToolManifestCoreTests
	{
		[Fact]
		public void OmittedLifecycleOwnerPreservesLegacyManagedManifest()
		{
			const string LegacyJson = """{"manualInstall":true,"runCommand":{"fileName":"Tool.exe"}}""";
			ToolConfig config = Assert.IsType<ToolConfig>(JsonSerializer.Deserialize<ToolConfig>(LegacyJson, ToolManifestJson.DeserializerOptions));

			Assert.Null(config.LifecycleOwner);
			Assert.Null(config.ExternalInstallation);
			Assert.Equal("Tool.exe", config.RunCommand?.FileName);
			Assert.True(ToolManifestValidator.Validate(config, null).IsValid);
			using JsonDocument output = JsonDocument.Parse(JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
			Assert.False(output.RootElement.TryGetProperty("lifecycleOwner", out _));
		}

		[Fact]
		public void ToolOwnedDescriptorRoundTripsWithoutBecomingManagedManifest()
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			string json = JsonSerializer.Serialize(descriptor, ToolManifestJson.SerializerOptions);
			ToolOwnedToolDescriptor restored = Assert.IsType<ToolOwnedToolDescriptor>(JsonSerializer.Deserialize<ToolOwnedToolDescriptor>(json, ToolManifestJson.DeserializerOptions));

			Assert.True(ToolManifestValidator.ValidateToolOwnedDescriptor(restored).IsValid);
			Assert.Equal(descriptor.Revision, restored.Revision);
			Assert.Equal("tool", restored.LifecycleOwner);
			Assert.Null(restored.Installer);
			Assert.Null(restored.UpdateCommand);
			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.RuntimeDeserializerOptions));
			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<LegacyManagedManifestReader>(json, ToolManifestJson.DeserializerOptions));
			Assert.False(ToolManifestValidator.Validate(restored, null).IsValid);
		}

		[Fact]
		public void ToolOwnedDescriptorRejectsNullDescriptionFromJson()
		{
			JsonObject json = Assert.IsType<JsonObject>(JsonSerializer.SerializeToNode(ToolOwnedDescriptorFixture.Create(), ToolManifestJson.SerializerOptions));
			json["description"] = null;
			ToolOwnedToolDescriptor descriptor = Assert.IsType<ToolOwnedToolDescriptor>(json.Deserialize<ToolOwnedToolDescriptor>(ToolManifestJson.DeserializerOptions));

			Assert.Contains(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).Issues,
				issue => issue.Severity == ToolManifestValidationSeverity.Error && issue.Path == "description");
		}

		[Theory]
		[InlineData(0)]
		[InlineData(3)]
		[InlineData(Int32.MaxValue)]
		public void ToolOwnedDescriptorRejectsUnsupportedContractVersion(int version)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			descriptor.ContractVersion = version;
			Assert.Contains(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).Issues,
				issue => issue.Severity == ToolManifestValidationSeverity.Error && issue.Path == "contractVersion");
		}

		[Theory]
		[InlineData(null)]
		[InlineData("managed")]
		[InlineData("Tool")]
		[InlineData("unknown-owner")]
		public void ToolOwnedDescriptorRequiresExplicitToolAuthority(string? owner)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			descriptor.LifecycleOwner = owner;
			Assert.False(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).IsValid);
			if (owner is "Tool" or "unknown-owner")
			{
				Assert.False(ToolManifestValidator.Validate(new ToolConfig { LifecycleOwner = owner }, null).IsValid);
			}
		}

		[Theory]
		[InlineData(@"C:\Program Files\Tool\Tool.exe", true)]
		[InlineData(@"%LOCALAPPDATA%\Tool\Tool.exe", true)]
		[InlineData(@"%ProgramFiles(x86)%\Tool\Tool.EXE", true)]
		[InlineData(@"\\server\share\Tool.exe", true)]
		[InlineData("Tool.exe", false)]
		[InlineData(@"Tools\Tool.exe", false)]
		[InlineData(@"C:Tool.exe", false)]
		[InlineData(@"\Tool.exe", false)]
		[InlineData(@"\\Tool.exe", false)]
		[InlineData(@"C:\Tool.dll", false)]
		[InlineData(@"C:\Tool.exe:stream.exe", false)]
		[InlineData(" C:\\Tool.exe ", false)]
		[InlineData("", false)]
		public void ToolOwnedPresenceRequiresExplicitWindowsExecutable(string path, bool valid)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			descriptor.ExternalInstallation!.ExecutablePath = path;
			Assert.Equal(valid, ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).IsValid);
		}

		[Theory]
		[InlineData("OwnerLauncher.exe")]
		[InlineData(@"scripts\owner.cmd")]
		[InlineData(@"%LOCALAPPDATA%\Tool\Tool.exe")]
		[InlineData(@"C:\Program Files\Owner Tool\Tool.exe")]
		public void ToolOwnedDescriptorPreservesOwnerLaunchCommandSyntax(string fileName)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			descriptor.RunCommand!.FileName = fileName;
			string json = JsonSerializer.Serialize(descriptor, ToolManifestJson.SerializerOptions);
			ToolOwnedToolDescriptor restored = Assert.IsType<ToolOwnedToolDescriptor>(JsonSerializer.Deserialize<ToolOwnedToolDescriptor>(json, ToolManifestJson.DeserializerOptions));

			Assert.True(ToolManifestValidator.ValidateToolOwnedDescriptor(restored).IsValid);
			Assert.Equal(fileName, restored.RunCommand?.FileName);
		}

		[Theory]
		[InlineData(null, false)]
		[InlineData("", false)]
		[InlineData(" ", false)]
		[InlineData("\t\r\n", false)]
		[InlineData("\u00A0\u3000", false)]
		[InlineData(null, true)]
		[InlineData("", true)]
		[InlineData(" ", true)]
		[InlineData("\t\r\n", true)]
		[InlineData("\u00A0\u3000", true)]
		public void RunCommandValidationRejectsEmptyLeafFileNames(string? fileName, bool profile)
		{
			// Validate typed input independently of JSON parsing.
			ToolCommand leaf = new ToolCommand { FileName = fileName! };
			ToolCommand command = profile
				? new ToolCommand { FileName = String.Empty, Children = new List<ToolCommand> { new ToolCommand(), leaf } }
				: leaf;
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			descriptor.RunCommand = command;
			string expectedPath = profile ? "runCommand[1].fileName" : "runCommand.fileName";

			ToolManifestValidationResult toolOwned = ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor);
			Assert.False(toolOwned.IsValid);
			Assert.Contains(toolOwned.Issues, issue => issue.Severity == ToolManifestValidationSeverity.Error && issue.Path == expectedPath);

			ToolManifestValidationResult managed = ToolManifestValidator.Validate(new ToolConfig { RunCommand = command }, null);
			Assert.False(managed.IsValid);
			Assert.Contains(managed.Issues, issue => issue.Severity == ToolManifestValidationSeverity.Error && issue.Path == expectedPath);
		}

		[Theory]
		[InlineData(" ", false)]
		[InlineData("\t\r\n", false)]
		[InlineData("\u00A0\u3000", false)]
		[InlineData(" ", true)]
		[InlineData("\t\r\n", true)]
		[InlineData("\u00A0\u3000", true)]
		public void RunCommandJsonRejectsWhitespaceOnlyLeafFileNames(string fileName, bool profile)
		{
			string leafJson = JsonSerializer.Serialize(new { fileName });
			string commandJson = profile ? $"[{{}}, {leafJson}]" : leafJson;
			string json = $$"""{"runCommand":{{commandJson}}}""";
			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions));

			ToolCommand leaf = new ToolCommand { FileName = fileName };
			ToolCommand command = profile
				? new ToolCommand { Children = new List<ToolCommand> { new ToolCommand(), leaf } }
				: leaf;
			Assert.Throws<JsonException>(() => JsonSerializer.Serialize(new ToolConfig { RunCommand = command }, ToolManifestJson.SerializerOptions));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void RunCommandValidationRejectsEmptyProfileContainers(bool nested)
		{
			ToolCommand empty = new ToolCommand { Children = new List<ToolCommand>() };
			ToolCommand command = nested
				? new ToolCommand { Children = new List<ToolCommand> { new ToolCommand(), empty } }
				: empty;
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			descriptor.RunCommand = command;
			string expectedPath = nested ? "runCommand[1]" : "runCommand";

			ToolManifestValidationResult toolOwned = ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor);
			Assert.False(toolOwned.IsValid);
			Assert.Contains(toolOwned.Issues, issue => issue.Severity == ToolManifestValidationSeverity.Error && issue.Path == expectedPath);

			ToolManifestValidationResult managed = ToolManifestValidator.Validate(new ToolConfig { RunCommand = command }, null);
			Assert.False(managed.IsValid);
			Assert.Contains(managed.Issues, issue => issue.Severity == ToolManifestValidationSeverity.Error && issue.Path == expectedPath);
		}

		[Theory]
		[InlineData("{}", 1)]
		[InlineData("[{},{}]", 2)]
		public void ToolOwnedDescriptorPreservesDefaultCommandAndProfileContainers(string json, int profileCount)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			JsonObject document = Assert.IsType<JsonObject>(JsonSerializer.SerializeToNode(descriptor, ToolManifestJson.SerializerOptions));
			document["runCommand"] = System.Text.Json.Nodes.JsonNode.Parse(json);
			descriptor = Assert.IsType<ToolOwnedToolDescriptor>(document.Deserialize<ToolOwnedToolDescriptor>(ToolManifestJson.DeserializerOptions));

			ToolCommand command = Assert.IsType<ToolCommand>(descriptor.RunCommand);
			Assert.Equal(profileCount, command.GetProfiles().Count);
			Assert.All(command.GetProfiles(), profile => Assert.Equal("cmd.exe", profile.FileName));
			Assert.True(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).IsValid);
			Assert.True(ToolManifestValidator.Validate(new ToolConfig { RunCommand = command }, null).IsValid);
		}

		[Theory]
		[InlineData("installer")]
		[InlineData("update")]
		[InlineData("two-setup-actions")]
		[InlineData("no-identity")]
		[InlineData("no-launch")]
		[InlineData("bad-id")]
		public void ToolOwnedDescriptorRejectsContradictoryOrIncompleteAuthority(string fault)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			switch (fault)
			{
				case "installer": descriptor.Installer = new ToolInstallerConfig { Type = "msi" }; break;
				case "update": descriptor.UpdateCommand = new ToolCommand(); break;
				case "two-setup-actions": descriptor.InstallCommand = new ToolCommand(); break;
				case "no-identity": descriptor.ExternalInstallation = null; break;
				case "no-launch": descriptor.RunCommand = null; break;
				case "bad-id": descriptor.Id = "../outside"; break;
			}
			Assert.False(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).IsValid);
		}

		[Fact]
		public void ToolOwnedDiscoveryOnlyAndOwnerCommandDescriptorsNeedNoUpdateCommand()
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			descriptor.ExternalInstallation!.SetupUrl = null;
			Assert.True(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).IsValid);
			descriptor.InstallCommand = new ToolCommand { FileName = "powershell.exe", Arguments = new List<string> { "-Command", "owner-controlled-setup" } };
			descriptor.InstalledVersion = new ToolInstalledVersionConfig { WindowsProductVersionPath = descriptor.ExternalInstallation.ExecutablePath };
			Assert.True(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).IsValid);
		}

		[Theory]
		[InlineData("https://example.invalid/setup", true)]
		[InlineData("HTTPS://example.invalid/setup", true)]
		[InlineData("https://example.invalid?contact=a@b.invalid", true)]
		[InlineData("http://example.invalid/setup", false)]
		[InlineData("file:///C:/setup.exe", false)]
		[InlineData("https://user:password@example.invalid/setup", false)]
		[InlineData("https://example.invalid/a b", false)]
		[InlineData("setup", false)]
		public void ToolOwnedBrowserHandoffRequiresTrustedHttpsDestination(string url, bool valid)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			descriptor.ExternalInstallation!.SetupUrl = url;
			Assert.Equal(valid, ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).IsValid);
		}

		[Theory]
		[InlineData(null, true)]
		[InlineData("Acme Store", true)]
		[InlineData("", false)]
		[InlineData(" ", false)]
		[InlineData(" Acme Store", false)]
		public void ToolOwnedSourceNameIsOptionalButCannotBeBlank(string? sourceName, bool valid)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			descriptor.ExternalInstallation!.SourceName = sourceName;
			// A blank value would show an empty source chip instead of hiding it.
			Assert.Equal(valid, ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).IsValid);
		}

		[Fact]
		public void ToolOwnedSchemaRequiresVersionIdentityAndSeparatesApplicationAuthority()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream, toolOwned: true);
			using JsonDocument schema = JsonDocument.Parse(stream.ToArray());
			JsonElement root = schema.RootElement;
			Assert.Contains(root.GetProperty("required").EnumerateArray(), field => field.GetString() == "contractVersion");
			Assert.Contains(root.GetProperty("required").EnumerateArray(), field => field.GetString() == "externalInstallation");
			Assert.Equal(new[] { 1, 2 }, root.GetProperty("properties").GetProperty("contractVersion").GetProperty("enum").EnumerateArray().Select(value => value.GetInt32()));
			Assert.Equal("tool", root.GetProperty("properties").GetProperty("lifecycleOwner").GetProperty("enum")[0].GetString());
			Assert.Contains(root.GetProperty("not").GetProperty("anyOf").EnumerateArray(),
				condition => condition.GetProperty("required").EnumerateArray().Any(field => field.GetString() == "updateCommand"));
			JsonElement installation = root.GetProperty("properties").GetProperty("externalInstallation");
			Assert.Equal(1, installation.GetProperty("properties").GetProperty("sourceName").GetProperty("minLength").GetInt32());
			Assert.DoesNotContain(installation.GetProperty("required").EnumerateArray(), field => field.GetString() == "sourceName");

			using MemoryStream managedStream = new MemoryStream();
			ToolManifestSchema.Write(managedStream);
			using JsonDocument managed = JsonDocument.Parse(managedStream.ToArray());
			Assert.False(managed.RootElement.GetProperty("properties").TryGetProperty("externalInstallation", out _));
			Assert.Equal("managed", managed.RootElement.GetProperty("properties").GetProperty("lifecycleOwner").GetProperty("enum")[0].GetString());
		}

		[Theory]
		[InlineData("windows", "codex")]
		[InlineData("macos", "claude-desktop")]
		public void FixedAdapterVersionTwoRoundTripsAndPreservesVersionOneIdentity(string platform, string adapter)
		{
			ToolOwnedToolDescriptor descriptor = ToolManifestAuthoring.CreateFixedAdapterDescriptor("external-adapter-fixture", "adapter-revision", "Fixture", "Host installation only",
				platform, adapter, "Owner", "Official source", "https://example.invalid/setup");
			string json = JsonSerializer.Serialize(descriptor, ToolManifestJson.SerializerOptions);
			ToolOwnedToolDescriptor restored = Assert.IsType<ToolOwnedToolDescriptor>(JsonSerializer.Deserialize<ToolOwnedToolDescriptor>(json, ToolManifestJson.DeserializerOptions));
			Assert.True(ToolManifestValidator.ValidateToolOwnedDescriptor(restored).IsValid);
			Assert.Equal(2, restored.ContractVersion);
			Assert.Equal(platform, restored.Platform);
			Assert.Equal(adapter, restored.ExternalInstallation!.AdapterId);
			Assert.Empty(restored.ExternalInstallation.ExecutablePath);
			Assert.Null(restored.InstallCommand);
			Assert.Null(restored.UninstallCommand);
			Assert.True(ToolManifestValidator.ValidateToolOwnedDescriptor(ToolOwnedDescriptorFixture.Create()).IsValid);
			// A version-one reader requires exactly 1 before using its Windows executable semantics.
			Assert.NotEqual(1, JsonDocument.Parse(json).RootElement.GetProperty("contractVersion").GetInt32());
			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.RuntimeDeserializerOptions));
		}

		[Theory]
		[InlineData("replacement-command")]
		[InlineData("replacement-executable")]
		[InlineData("replacement-removal")]
		[InlineData("missing-adapter")]
		[InlineData("platform")]
		public void FixedAdapterVersionTwoRejectsCatalogReplacementBehavior(string fault)
		{
			ToolOwnedToolDescriptor descriptor = ToolManifestAuthoring.CreateFixedAdapterDescriptor("external-fixture", "r1", "Fixture", "Fixture", "windows", "codex", "Owner", "npm", "https://example.invalid");
			switch (fault)
			{
				case "replacement-command": descriptor.InstallCommand = new ToolCommand { FileName = "replacement.exe" }; break;
				case "replacement-removal": descriptor.UninstallCommand = new ToolCommand { FileName = "replacement.exe" }; break;
				case "replacement-executable": descriptor.ExternalInstallation!.ExecutablePath = @"C:\node.exe"; break;
				case "missing-adapter": descriptor.ExternalInstallation!.AdapterId = null; break;
				case "platform": descriptor.Platform = "unknown"; break;
			}
			Assert.False(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).IsValid);
		}

		[Fact]
		public void VersionOneCannotSilentlyAcquireFixedAdapterSemantics()
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			descriptor.ExternalInstallation!.AdapterId = "codex";
			Assert.Contains(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).Issues, issue => issue.Path == "externalInstallation.adapterId");
		}

		[Fact]
		public void ToolOwnedAuthoringRoundTripRejectsInvalidReplacement()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("ToolOwnedAuthoring-");
			try
			{
				FileReference file = new FileReference(Path.Combine(directory.FullName, "ToolOwnedTool.json"));
				ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
				ToolManifestAuthoring.WriteToolOwnedDescriptor(file, descriptor);
				byte[] original = FileReference.ReadAllBytes(file);
				Assert.Equal(descriptor.Revision, ToolManifestJson.LoadToolOwnedDescriptor(file).Revision);
				descriptor.ContractVersion = 2;
				Assert.Throws<InvalidDataException>(() => ToolManifestAuthoring.WriteToolOwnedDescriptor(file, descriptor));
				Assert.Equal(original, FileReference.ReadAllBytes(file));
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public void ToolOwnedDescriptorRecoversCompleteIncomingTransaction()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("ToolOwnedRecovery-");
			try
			{
				FileReference file = new FileReference(Path.Combine(directory.FullName, "ToolOwnedTool.json"));
				ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
				string json = JsonSerializer.Serialize(descriptor, ToolManifestJson.SerializerOptions);
				File.WriteAllText(file.FullName + ".incoming", json);

				ToolOwnedToolDescriptor recovered = ToolManifestJson.LoadToolOwnedDescriptor(file);

				Assert.Equal(descriptor.Id, recovered.Id);
				Assert.Equal(descriptor.Revision, recovered.Revision);
				Assert.Equal(json, FileReference.ReadAllText(file));
				Assert.False(File.Exists(file.FullName + ".incoming"));
				Assert.Equal(descriptor.Id, ToolManifestJson.LoadToolOwnedDescriptor(file).Id);
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Theory]
		[InlineData("{")]
		[InlineData("null")]
		[InlineData("{}")]
		[InlineData("unsupported-version")]
		public void ToolOwnedDescriptorDoesNotPromoteInvalidIncomingTransaction(string json)
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("ToolOwnedInvalidRecovery-");
			try
			{
				FileReference file = new FileReference(Path.Combine(directory.FullName, "ToolOwnedTool.json"));
				if (json == "unsupported-version")
				{
					ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
					descriptor.ContractVersion = 2;
					json = JsonSerializer.Serialize(descriptor, ToolManifestJson.SerializerOptions);
				}
				File.WriteAllText(file.FullName + ".incoming", json);

				IOException exception = Assert.Throws<IOException>(() => ToolManifestJson.LoadToolOwnedDescriptor(file));

				Assert.NotNull(exception.InnerException);
				Assert.False(FileReference.Exists(file));
				Assert.Equal(json, File.ReadAllText(file.FullName + ".incoming"));
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public void ToolOwnedDescriptorKeepsCommittedFileWhenIncomingTransactionExists()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("ToolOwnedCommittedRecovery-");
			try
			{
				FileReference file = new FileReference(Path.Combine(directory.FullName, "ToolOwnedTool.json"));
				ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create(revision: "committed");
				ToolManifestAuthoring.WriteToolOwnedDescriptor(file, descriptor);
				byte[] committed = FileReference.ReadAllBytes(file);
				File.WriteAllText(file.FullName + ".incoming", "{");

				Assert.Equal("committed", ToolManifestJson.LoadToolOwnedDescriptor(file).Revision);
				Assert.Equal(committed, FileReference.ReadAllBytes(file));
				Assert.Equal("{", File.ReadAllText(file.FullName + ".incoming"));
			}
			finally
			{
				directory.Delete(true);
			}
		}

		// Representative pre-feature managed reader. Unknown root members fail under the old strict settings.
		sealed class LegacyManagedManifestReader
		{
			public bool ManualInstall { get; set; }
			public ToolCommand? RunCommand { get; set; }
		}
	}
}
