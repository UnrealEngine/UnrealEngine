// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolManifestCoreTests
	{
		[Fact]
		public void SchemaDescribesWindowsFileVersionProbe()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			stream.Position = 0;

			using JsonDocument document = JsonDocument.Parse(stream);
			JsonElement manifestProperties = document.RootElement.GetProperty("properties");
			Assert.Equal("#/$defs/installedVersion", manifestProperties.GetProperty("installedVersion").GetProperty("$ref").GetString());

			JsonElement installedVersion = document.RootElement.GetProperty("$defs").GetProperty("installedVersion");
			Assert.False(installedVersion.GetProperty("additionalProperties").GetBoolean());
			Assert.Contains(installedVersion.GetProperty("oneOf")[0].GetProperty("required").EnumerateArray(), item => item.GetString() == "windowsFileVersionPath");
			Assert.Equal("string", installedVersion.GetProperty("properties").GetProperty("windowsFileVersionPath").GetProperty("type").GetString());
			Assert.Equal("string", installedVersion.GetProperty("properties").GetProperty("windowsProductVersionPath").GetProperty("type").GetString());
		}

		[Theory]
		[InlineData("Tool.exe", true)]
		[InlineData(@"C:\Program Files\Tool\Tool.exe", true)]
		[InlineData(@"%LOCALAPPDATA%\Tool\Tool.exe", true)]
		[InlineData(@"..\Tool.exe", false)]
		[InlineData(@"Tools\Tool.exe", false)]
		[InlineData("", false)]
		[InlineData(" Tool.exe ", false)]
		public void ProductVersionManifestRoundTripsAndUsesExistingPathRules(string path, bool valid)
		{
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig { WindowsProductVersionPath = path },
			};
			byte[] json = JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions);
			ToolConfig restored = Assert.IsType<ToolConfig>(JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions));

			Assert.Equal(path, restored.InstalledVersion?.WindowsProductVersionPath);
			Assert.Equal(valid, ToolManifestValidator.Validate(restored, packageDir: null).IsValid);
		}

		[Fact]
		public void ProductAndFileVersionCannotBothControlInstalledVersion()
		{
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = "Tool.exe",
					WindowsProductVersionPath = "Tool.exe",
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null);
			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, issue => issue.Path == "installedVersion");
		}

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
		public void SchemaAllowsAtMostOneWorkspaceTemplateInRunCommand()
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
			// Only the entry that sets workspaceTool gets the template definition, so plain entries never advertise placeholder expansion
			JsonElement profileItems = runCommandOptions[2].GetProperty("items");
			AssertWorkspaceTemplateCondition(profileItems.GetProperty("if"));
			Assert.Equal("#/$defs/workspaceToolCommand", profileItems.GetProperty("then").GetProperty("$ref").GetString());
			Assert.Equal("#/$defs/launchProfile", profileItems.GetProperty("else").GetProperty("$ref").GetString());
			AssertWorkspaceTemplateCondition(runCommandOptions[2].GetProperty("contains"));
			Assert.Equal(0, runCommandOptions[2].GetProperty("minContains").GetInt32());
			Assert.Equal(1, runCommandOptions[2].GetProperty("maxContains").GetInt32());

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
			Assert.DoesNotContain("project-context properties", profileProperties.GetProperty("arguments").GetProperty("description").GetString());
			Assert.Contains("not supported", profileProperties.GetProperty("fileName").GetProperty("description").GetString());
			Assert.False(profileProperties.TryGetProperty("workspaceTool", out _));
			Assert.False(profileProperties.TryGetProperty("requiredProjectPaths", out _));

			JsonElement manifestProperties = document.RootElement.GetProperty("properties");
			Assert.Equal("#/$defs/toolCommand", manifestProperties.GetProperty("installCommand").GetProperty("$ref").GetString());
			Assert.Equal("#/$defs/toolCommand", manifestProperties.GetProperty("updateCommand").GetProperty("$ref").GetString());
			Assert.Equal("#/$defs/toolCommand", manifestProperties.GetProperty("uninstallCommand").GetProperty("$ref").GetString());
		}

		static void AssertWorkspaceTemplateCondition(JsonElement condition)
		{
			Assert.True(condition.GetProperty("properties").GetProperty("workspaceTool").GetProperty("const").GetBoolean());
			Assert.Contains(condition.GetProperty("required").EnumerateArray(), item => item.GetString() == "workspaceTool");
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
		public void JsonRoundTripsInstalledVersion()
		{
			ToolConfig source = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = "%LOCALAPPDATA%\\Programs\\lore-desktop\\lore-desktop.exe",
				},
			};

			byte[] json = JsonSerializer.SerializeToUtf8Bytes(source, ToolManifestJson.SerializerOptions);
			ToolConfig result = JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions)!;

			Assert.Equal(source.InstalledVersion.WindowsFileVersionPath, result.InstalledVersion?.WindowsFileVersionPath);
		}

		[Theory]
		[InlineData("0.0.0")]
		[InlineData("255.255.65535")]
		public void MsiProductVersionAcceptsOnlyThreeNumericComponentsInMsiRanges(string version)
		{
			Assert.True(MsiProductVersion.IsValid(version));
		}

		[Theory]
		[InlineData("v1.2.3")]
		[InlineData("1.2")]
		[InlineData("1.2.3.4")]
		[InlineData("256.1.1")]
		[InlineData("1.256.1")]
		[InlineData("1.1.65536")]
		[InlineData("1.2.3-beta")]
		[InlineData(" 1.2.3")]
		public void MsiProductVersionRejectsPrefixFourthComponentLabelsMetadataAndWhitespace(string version)
		{
			Assert.False(MsiProductVersion.IsValid(version));
		}

		[Fact]
		public void InstalledVersionAllowsNoAuthorityOrExactlyOneAuthority()
		{
			ToolConfig[] configurations =
			{
				new ToolConfig(),
				new ToolConfig
				{
					InstalledVersion = new ToolInstalledVersionConfig { WindowsFileVersionPath = "Tool.exe" },
				},
				new ToolConfig
				{
					Installer = new ToolInstallerConfig { Type = "msi" },
					InstalledVersion = new ToolInstalledVersionConfig { WindowsMsiProductVersion = true },
				},
				new ToolConfig
				{
					InstalledVersion = new ToolInstalledVersionConfig
					{
						WindowsArpDisplayVersion = new WindowsArpDisplayVersionConfig
						{
							Hive = "currentUser",
							View = "registry64",
							Key = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Sample",
						},
					},
				},
			};

			foreach (ToolConfig configuration in configurations)
			{
				Assert.True(ToolManifestValidator.Validate(configuration, packageDir: null).IsValid);
			}
		}

		[Fact]
		public void InstalledVersionRejectsTwoOrThreeAuthorities()
		{
			ToolConfig[] configurations =
			{
				new ToolConfig
				{
					InstalledVersion = new ToolInstalledVersionConfig
					{
						WindowsFileVersionPath = "Tool.exe",
						WindowsMsiProductVersion = true,
					},
				},
				new ToolConfig
				{
					Installer = new ToolInstallerConfig { Type = "msi" },
					InstalledVersion = new ToolInstalledVersionConfig
					{
						WindowsFileVersionPath = "Tool.exe",
						WindowsMsiProductVersion = true,
						WindowsArpDisplayVersion = new WindowsArpDisplayVersionConfig
						{
							Hive = "currentUser",
							View = "registry32",
							Key = "Sample",
						},
					},
				},
			};

			foreach (ToolConfig configuration in configurations)
			{
				ToolManifestValidationResult result = ToolManifestValidator.Validate(configuration, packageDir: null);
				Assert.False(result.IsValid);
				Assert.Contains(result.Issues, issue => issue.Path == "installedVersion" && issue.Severity == ToolManifestValidationSeverity.Error);
			}
		}

		[Fact]
		public void InstalledVersionRejectsEmptyObject()
		{
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig(),
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, issue => issue.Path == "installedVersion" && issue.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void WindowsMsiProductVersionRejectsFalseWithValidMsiInstaller()
		{
			ToolConfig config = new ToolConfig
			{
				Installer = new ToolInstallerConfig { Type = "msi" },
				InstalledVersion = new ToolInstalledVersionConfig { WindowsMsiProductVersion = false },
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, issue => issue.Path == "installedVersion.windowsMsiProductVersion" && issue.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void WindowsMsiProductVersionMustBeTrueAndRequiresMsiInstaller()
		{
			ToolConfig falseAuthority = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig { WindowsMsiProductVersion = false },
			};
			ToolConfig nonMsiInstaller = new ToolConfig
			{
				Installer = new ToolInstallerConfig { Type = "zip" },
				InstalledVersion = new ToolInstalledVersionConfig { WindowsMsiProductVersion = true },
			};

			Assert.False(ToolManifestValidator.Validate(falseAuthority, packageDir: null).IsValid);
			Assert.False(ToolManifestValidator.Validate(nonMsiInstaller, packageDir: null).IsValid);
		}

		[Fact]
		public void MsiAuthorityRejectsInvalidMarketplaceVersion()
		{
			ToolConfig config = new ToolConfig
			{
				Installer = new ToolInstallerConfig { Type = "msi" },
				InstalledVersion = new ToolInstalledVersionConfig { WindowsMsiProductVersion = true },
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null, marketplaceVersion: "1.2.3-beta");

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, issue => issue.Path == "installedVersion.windowsMsiProductVersion" && issue.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void WindowsFileVersionAllowsAbsoluteEnvironmentReferenceOrBareExecutable()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows path qualification rules.");
			string[] paths = { @"C:\Program Files\Sample\Tool.exe", @"%UNREAL_TOOLBOX_MANIFEST_TEST_PATH%\Tool.exe", "Tool.exe" };
			foreach (string path in paths)
			{
				ToolConfig config = new ToolConfig
				{
					InstalledVersion = new ToolInstalledVersionConfig { WindowsFileVersionPath = path },
				};
				Assert.True(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
			}
		}

		[Theory]
		[InlineData(@".\Tool.exe")]
		[InlineData(@"Tools\Tool.exe")]
		[InlineData(@"..\Tool.exe")]
		public void WindowsFileVersionRejectsRelativePathsWithDirectoryComponents(string path)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows path qualification rules.");
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig { WindowsFileVersionPath = path },
			};

			Assert.False(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
		}

		[Fact]
		public void WindowsArpDisplayVersionRequiresKnownHiveViewAndNonblankKey()
		{
			ToolConfig[] configurations =
			{
				new ToolConfig
				{
					InstalledVersion = new ToolInstalledVersionConfig
					{
						WindowsArpDisplayVersion = new WindowsArpDisplayVersionConfig { Hive = "unknown", View = "registry32", Key = "Sample" },
					},
				},
				new ToolConfig
				{
					InstalledVersion = new ToolInstalledVersionConfig
					{
						WindowsArpDisplayVersion = new WindowsArpDisplayVersionConfig { Hive = "currentUser", View = "default", Key = "Sample" },
					},
				},
				new ToolConfig
				{
					InstalledVersion = new ToolInstalledVersionConfig
					{
						WindowsArpDisplayVersion = new WindowsArpDisplayVersionConfig { Hive = "localMachine", View = "registry64", Key = " " },
					},
				},
			};

			foreach (ToolConfig configuration in configurations)
			{
				Assert.False(ToolManifestValidator.Validate(configuration, packageDir: null).IsValid);
			}
		}

		[Fact]
		public void SchemaEncodesTheSameFourWayInstalledVersionUnion()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			stream.Position = 0;

			using JsonDocument document = JsonDocument.Parse(stream);
			JsonElement installedVersion = document.RootElement.GetProperty("$defs").GetProperty("installedVersion");
			Assert.False(installedVersion.GetProperty("additionalProperties").GetBoolean());
			Assert.Equal(4, installedVersion.GetProperty("oneOf").GetArrayLength());
		}

		[Fact]
		public void SchemaAlternativesRequireTheirAuthorityAndExcludeTheOtherAuthorities()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			stream.Position = 0;

			using JsonDocument document = JsonDocument.Parse(stream);
			JsonElement alternatives = document.RootElement.GetProperty("$defs").GetProperty("installedVersion").GetProperty("oneOf");
			string[] authorities = { "windowsFileVersionPath", "windowsMsiProductVersion", "windowsArpDisplayVersion", "windowsProductVersionPath" };
			for (int index = 0; index < authorities.Length; index++)
			{
				JsonElement alternative = alternatives[index];
				string authority = authorities[index];
				Assert.Contains(alternative.GetProperty("required").EnumerateArray(), item => item.GetString() == authority);

				JsonElement exclusions = alternative.GetProperty("not").GetProperty("anyOf");
				Assert.Equal(authorities.Length - 1, exclusions.GetArrayLength());
				for (int otherIndex = 0; otherIndex < authorities.Length; otherIndex++)
				{
					if (otherIndex == index)
					{
						continue;
					}

					string otherAuthority = authorities[otherIndex];
					Assert.Contains(exclusions.EnumerateArray(), exclusion => exclusion.GetProperty("required")[0].GetString() == otherAuthority);
				}
			}
		}

		[Fact]
		public void SchemaRequiresTrueForWindowsMsiProductVersion()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			stream.Position = 0;

			using JsonDocument document = JsonDocument.Parse(stream);
			JsonElement msiAuthority = document.RootElement.GetProperty("$defs").GetProperty("installedVersion").GetProperty("oneOf")[1];
			Assert.True(msiAuthority.GetProperty("properties").GetProperty("windowsMsiProductVersion").GetProperty("const").GetBoolean());
		}

		[Fact]
		public void SchemaRequiresMsiInstallerForWindowsMsiProductVersion()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			stream.Position = 0;

			using JsonDocument document = JsonDocument.Parse(stream);
			JsonElement root = document.RootElement;
			JsonElement condition = root.GetProperty("if");
			Assert.Contains(condition.GetProperty("required").EnumerateArray(), value => value.GetString() == "installedVersion");
			JsonElement installedVersion = condition.GetProperty("properties").GetProperty("installedVersion");
			Assert.Contains(installedVersion.GetProperty("required").EnumerateArray(), value => value.GetString() == "windowsMsiProductVersion");
			Assert.True(installedVersion.GetProperty("properties").GetProperty("windowsMsiProductVersion").GetProperty("const").GetBoolean());

			JsonElement consequence = root.GetProperty("then");
			Assert.Contains(consequence.GetProperty("required").EnumerateArray(), value => value.GetString() == "installer");
			Assert.Equal("msi", consequence.GetProperty("properties").GetProperty("installer").GetProperty("properties").GetProperty("type").GetProperty("const").GetString());
		}

		[Fact]
		public void SchemaConstrainsInstallerDeclaration()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			stream.Position = 0;

			using JsonDocument document = JsonDocument.Parse(stream);
			JsonElement installer = document.RootElement.GetProperty("$defs").GetProperty("installer");
			JsonElement properties = installer.GetProperty("properties");
			Assert.Equal("msi", properties.GetProperty("type").GetProperty("const").GetString());
			Assert.Equal("string", properties.GetProperty("upgradeCode").GetProperty("type").GetString());

			string pathPattern = properties.GetProperty("path").GetProperty("pattern").GetString()!;
			Assert.Matches(pathPattern, ".msi");
			Assert.Matches(pathPattern, "nested/ToolInstaller.msi");
			Assert.DoesNotMatch(pathPattern, " ");
			Assert.DoesNotMatch(pathPattern, "../ToolInstaller.msi");
			Assert.DoesNotMatch(pathPattern, "ToolInstaller.MSI");
			Assert.DoesNotMatch(pathPattern, "ToolInstaller.msi\n");

			string productCodePattern = properties.GetProperty("productCode").GetProperty("pattern").GetString()!;
			Assert.Matches(productCodePattern, "11111111-2222-4333-8444-555555555555");
			Assert.Matches(productCodePattern, "{11111111-2222-4333-8444-555555555555}");
			Assert.DoesNotMatch(productCodePattern, "not-a-guid");
			Assert.DoesNotMatch(productCodePattern, "00000000-0000-0000-0000-000000000000");
			Assert.DoesNotMatch(productCodePattern, "11111111-2222-4333-8444-555555555555\n");
			Assert.Equal(productCodePattern, properties.GetProperty("upgradeCode").GetProperty("pattern").GetString());
		}

		[Fact]
		public void SchemaRequiresRunCommandAndExcludesLegacyCommandsForInstaller()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			stream.Position = 0;

			using JsonDocument document = JsonDocument.Parse(stream);
			JsonElement installerDependency = document.RootElement.GetProperty("dependentSchemas").GetProperty("installer");
			Assert.Contains(installerDependency.GetProperty("required").EnumerateArray(), item => item.GetString() == "runCommand");
			JsonElement exclusions = installerDependency.GetProperty("not").GetProperty("anyOf");
			Assert.Equal(new[] { "installCommand", "updateCommand", "uninstallCommand", "postInstallCommand", "launchers" }, exclusions.EnumerateArray().Select(item => item.GetProperty("required")[0].GetString()));
		}

		[Fact]
		public void ValidatorRejectsBlankWindowsFileVersionPath()
		{
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = " ",
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, issue => issue.Path == "installedVersion.windowsFileVersionPath" && issue.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ValidatorRejectsRelativeWindowsFileVersionPath()
		{
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = "Tools\\lore-desktop.exe",
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, issue => issue.Path == "installedVersion.windowsFileVersionPath" && issue.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ValidatorAcceptsIdentifierShapedLiteralPercentSegmentInAbsoluteWindowsFileVersionPath()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows path qualification rules.");
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = @"C:\Tools\%literal%\Tool.exe",
				},
			};

			Assert.True(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
		}

		[Fact]
		public void ValidatorAcceptsParenthesizedWindowsEnvironmentVariableName()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows path qualification rules.");
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = @"%ProgramFiles(x86)%\Vendor\Tool.exe",
				},
			};

			Assert.True(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
		}

		[Fact]
		public void ValidatorAcceptsLiteralPercentCharactersInAbsoluteWindowsFileVersionPath()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows path qualification rules.");
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = @"C:\Tools\100%_Backup\Bin\50%_Tool.exe",
				},
			};

			Assert.True(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
		}

		[Theory]
		[InlineData(@" C:\Tools\Tool.exe")]
		[InlineData(@"C:\Tools\Tool.exe ")]
		public void ValidatorRejectsWhitespacePaddedWindowsFileVersionPathOnEveryPlatform(string path)
		{
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig { WindowsFileVersionPath = path },
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, issue => issue.Path == "installedVersion.windowsFileVersionPath"
				&& issue.Message == "Value must not contain leading or trailing whitespace.");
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

		// A tool such as Build Storage Tool needs a plain launch for users without a workspace, plus one launch per workspace
		[Fact]
		public void JsonLoadsOneWorkspaceTemplateAlongsidePlainProfiles()
		{
			const string Json = """
				{
				  "runCommand": [
				    {
				      "name": "Default",
				      "fileName": "LauncherTool.exe"
				    },
				    {
				      "name": "$(DisplayName)",
				      "workspaceTool": true,
				      "fileName": "LauncherTool.exe",
				      "arguments": ["$(ProjectFile)"]
				    }
				  ]
				}
				""";

			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions)!;

			Assert.False(config.RunCommand!.WorkspaceTool);
			Assert.Collection(
				config.RunCommand.Children!,
				profile => Assert.False(profile.WorkspaceTool),
				profile => Assert.True(profile.WorkspaceTool));
			Assert.Same(config.RunCommand.Children![1], config.RunCommand.GetWorkspaceTemplate());
			Assert.True(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
		}

		[Fact]
		public void JsonRoundTripsOneWorkspaceTemplateAlongsidePlainProfiles()
		{
			ToolConfig source = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "Default", FileName = "LauncherTool.exe" },
						new ToolCommand { Name = "$(DisplayName)", FileName = "LauncherTool.exe", Arguments = new List<string> { "$(ProjectFile)" }, WorkspaceTool = true, RequiredProjectPaths = new List<string> { "Build/LauncherTool" } }
					}
				}
			};

			byte[] json = JsonSerializer.SerializeToUtf8Bytes(source, ToolManifestJson.SerializerOptions);
			ToolConfig result = JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions)!;

			Assert.Collection(
				result.RunCommand!.Children!,
				profile =>
				{
					Assert.Equal("Default", profile.Name);
					Assert.False(profile.WorkspaceTool);
				},
				profile =>
				{
					Assert.True(profile.WorkspaceTool);
					Assert.Equal(new[] { "$(ProjectFile)" }, profile.Arguments);
					Assert.Equal(new[] { "Build/LauncherTool" }, profile.RequiredProjectPaths);
				});
		}

		// Two templates would make it ambiguous which one generates the workspace launches
		[Fact]
		public void JsonRejectsTwoWorkspaceTemplatesInProfileArray()
		{
			const string Json = """
				{
				  "runCommand": [
				    { "name": "Default", "fileName": "LauncherTool.exe" },
				    { "name": "First", "workspaceTool": true, "fileName": "LauncherTool.exe" },
				    { "name": "Second", "workspaceTool": true, "fileName": "LauncherTool.exe" }
				  ]
				}
				""";

			JsonException exception = Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions));
			Assert.Contains("at most one workspaceTool entry", exception.Message);
		}

		[Fact]
		public void JsonRejectsTwoWorkspaceTemplatesInProfileArrayDuringWrite()
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "First", FileName = "LauncherTool.exe", WorkspaceTool = true },
						new ToolCommand { Name = "Second", FileName = "LauncherTool.exe", WorkspaceTool = true }
					}
				}
			};

			JsonException exception = Assert.Throws<JsonException>(() => JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions));
			Assert.Contains("at most one workspaceTool entry", exception.Message);
		}

		[Fact]
		public void ValidatorRejectsTwoWorkspaceTemplatesAndChecksTemplatePathsInsideProfileArray()
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "First", FileName = "LauncherTool.exe", WorkspaceTool = true, RequiredProjectPaths = new List<string> { "../outside" } },
						new ToolCommand { Name = "Second", FileName = "LauncherTool.exe", WorkspaceTool = true }
					}
				}
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, issue => issue.Severity == ToolManifestValidationSeverity.Error && issue.Path == "runCommand" && issue.Message.Contains("at most one workspaceTool entry", StringComparison.Ordinal));
			Assert.Contains(result.Issues, issue => issue.Severity == ToolManifestValidationSeverity.Error && issue.Path == "runCommand[0].requiredProjectPaths[0]");
		}

		// The array itself is not a launch, so it can never be the workspace template or carry its required paths
		[Theory]
		[InlineData(true, false)]
		[InlineData(false, true)]
		public void ValidatorRejectsWorkspaceFieldsOnProfileArrayItself(bool workspaceTool, bool requiredProjectPaths)
		{
			ToolCommand container = new ToolCommand
			{
				FileName = String.Empty,
				WorkspaceTool = workspaceTool,
				RequiredProjectPaths = requiredProjectPaths ? new List<string> { "Build/LauncherTool" } : null,
				Children = new List<ToolCommand>
				{
					new ToolCommand { Name = "Default", FileName = "LauncherTool.exe" },
					new ToolCommand { Name = "Workspace", FileName = "LauncherTool.exe", WorkspaceTool = true }
				}
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(new ToolConfig { RunCommand = container }, packageDir: null);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, issue => issue.Severity == ToolManifestValidationSeverity.Error && issue.Path == "runCommand");
			Assert.Same(container.Children[1], container.GetWorkspaceTemplate());
		}

		// Required paths only gate generated workspace launches, so writing them on a plain entry must fail rather than drop them
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void JsonRejectsRequiredProjectPathsOnPlainProfileInsideProfileArrayDuringWrite(bool empty)
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "Workspace", FileName = "LauncherTool.exe", WorkspaceTool = true },
						new ToolCommand { Name = "Default", FileName = "LauncherTool.exe", RequiredProjectPaths = empty ? new List<string>() : new List<string> { "Build/LauncherTool" } }
					}
				}
			};

			Assert.Throws<JsonException>(() => JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions));
			Assert.False(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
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
		public void JsonLoadsRequiredProjectPathsOnWorkspaceTemplateInsideProfileArray()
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

			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions)!;

			Assert.Equal(new[] { "Build/LauncherTool" }, config.RunCommand!.GetWorkspaceTemplate()!.RequiredProjectPaths);
		}

		// Required paths only gate generated workspace launches, so a plain launch must not carry them
		[Fact]
		public void JsonRejectsRequiredProjectPathsOnPlainProfileInsideProfileArray()
		{
			const string Json = """
				{
				  "runCommand": [
				    { "name": "Workspace", "workspaceTool": true, "fileName": "LauncherTool.exe" },
				    { "name": "Default", "fileName": "LauncherTool.exe", "requiredProjectPaths": ["Build/LauncherTool"] }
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
		[InlineData("""{"updateCommand":{"name":"Profile"}}""")]
		[InlineData("""{"uninstallCommand":{"children":[]}}""")]
		[InlineData("""{"popupMenu":{"label":"Action","command":{"workspaceTool":true}}}""")]
		[InlineData("""{"popupMenu":{"label":"Action","command":{"requiredProjectPaths":[]}}}""")]
		public void JsonRejectsLaunchProfilePropertiesOnNonLaunchCommands(string json)
		{
			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions));
		}

		[Fact]
		public void InstallerDeclarationSelectsNestedMsiAndCanonicalizesProductCode()
		{
			string packagePath = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(InstallerDeclarationSelectsNestedMsiAndCanonicalizesProductCode), Guid.NewGuid().ToString("N"));
			DirectoryReference packageDir = new DirectoryReference(packagePath);
			FileReference manifestFile = FileReference.Combine(packageDir, "Toolbox.json");
			FileReference packageFile = FileReference.Combine(packageDir, "Installers", "ToolInstaller.msi");
			try
			{
				Directory.CreateDirectory(packageFile.Directory!.FullName);
				File.WriteAllBytes(packageFile.FullName, Array.Empty<byte>());
				File.WriteAllText(manifestFile.FullName, """
					{
					  "installer": {
					    "type": "msi",
					    "path": "Installers/ToolInstaller.msi",
					    "productCode": "{11111111-2222-4333-8444-555555555555}"
					  },
					  "runCommand": {
					    "fileName": "ToolboxLauncher.exe"
					  }
					}
					""");

				MsiInstallerDeclaration declaration = Assert.IsType<MsiInstallerDeclaration>(MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));

				Assert.Equal(packageFile, declaration.PackageFile);
				Assert.Equal("11111111-2222-4333-8444-555555555555", declaration.ProductCode);
				Assert.Equal("msi", declaration.Config.Installer?.Type);
			}
			finally
			{
				if (Directory.Exists(packagePath))
				{
					Directory.Delete(packagePath, true);
				}
			}
		}

		[Theory]
		[InlineData("{11111111-2222-4333-8444-555555555555}", true)]
		[InlineData("not-a-guid", false)]
		[InlineData("00000000-0000-0000-0000-000000000000", false)]
		public void InstallerUpgradeCodeNormalizesValidGuidAndRejectsInvalidGuid(string upgradeCode, bool isValid)
		{
			string manifest = $$"""
				{
				  "installer": {
				    "type": "msi",
				    "path": "ToolInstaller.msi",
				    "productCode": "11111111-2222-4333-8444-555555555555",
				    "upgradeCode": "{{upgradeCode}}"
				  },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" }
				}
				""";

			WithInstallerPackage(nameof(InstallerUpgradeCodeNormalizesValidGuidAndRejectsInvalidGuid), manifest, (manifestFile, packageDir) =>
			{
				if (isValid)
				{
					MsiInstallerDeclaration declaration = Assert.IsType<MsiInstallerDeclaration>(MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));
					Assert.Equal("11111111-2222-4333-8444-555555555555", declaration.UpgradeCode);
				}
				else
				{
					Assert.Throws<InvalidDataException>(() => MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));
				}
			});
		}

		[Theory]
		[InlineData("null")]
		[InlineData("[]")]
		[InlineData("\"msi\"")]
		public void InstallerDeclarationRejectsNullOrNonObjectValue(string installerValue)
		{
			string packagePath = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(InstallerDeclarationRejectsNullOrNonObjectValue), Guid.NewGuid().ToString("N"));
			DirectoryReference packageDir = new DirectoryReference(packagePath);
			FileReference manifestFile = FileReference.Combine(packageDir, "Toolbox.json");
			try
			{
				Directory.CreateDirectory(packagePath);
				File.WriteAllText(manifestFile.FullName, $$"""
					{
					  "installer": {{installerValue}},
					  "runCommand": {
					    "fileName": "ToolboxLauncher.exe"
					  }
					}
					""");

				Assert.Throws<InvalidDataException>(() => MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));
			}
			finally
			{
				if (Directory.Exists(packagePath))
				{
					Directory.Delete(packagePath, true);
				}
			}
		}

		[Fact]
		public void InstallerDeclarationRequiresExplicitNonWhitespaceFileName()
		{
			string packagePath = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(InstallerDeclarationRequiresExplicitNonWhitespaceFileName), Guid.NewGuid().ToString("N"));
			DirectoryReference packageDir = new DirectoryReference(packagePath);
			FileReference manifestFile = FileReference.Combine(packageDir, "Toolbox.json");
			try
			{
				Directory.CreateDirectory(packagePath);
				File.WriteAllBytes(Path.Combine(packagePath, "ToolInstaller.msi"), Array.Empty<byte>());
				File.WriteAllText(manifestFile.FullName, """
					{
					  "installer": {
					    "type": "msi",
					    "path": "ToolInstaller.msi",
					    "productCode": "11111111-2222-4333-8444-555555555555"
					  },
					  "runCommand": { "arguments": ["--sample"] }
					}
					""");

				InvalidDataException exception = Assert.Throws<InvalidDataException>(() => MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));
				Assert.DoesNotContain(manifestFile.FullName, exception.Message);
				Assert.Contains("runCommand", exception.Message);
			}
			finally
			{
				if (Directory.Exists(packagePath))
				{
					Directory.Delete(packagePath, true);
				}
			}
		}

		[Theory]
		[InlineData("""
			{
			  "installer": {
			    "type": "msi",
			    "path": "ToolInstaller.msi",
			    "productCode": "11111111-2222-4333-8444-555555555555",
			    "unexpected": true
			  },
			  "runCommand": { "fileName": "ToolboxLauncher.exe" }
			}
			""")]
		[InlineData("""
			{
			  "installer": {
			    "type": "msi",
			    "Type": "msi",
			    "path": "ToolInstaller.msi",
			    "productCode": "11111111-2222-4333-8444-555555555555"
			  },
			  "runCommand": { "fileName": "ToolboxLauncher.exe" }
			}
			""")]
		[InlineData("""
			{
			  "Installer": {
			    "type": "msi",
			    "path": "ToolInstaller.msi",
			    "productCode": "11111111-2222-4333-8444-555555555555"
			  },
			  "runCommand": { "fileName": "ToolboxLauncher.exe" }
			}
			""")]
		[InlineData("""
			{
			  "installer": {
			    "type": "msi",
			    "path": "ToolInstaller.msi",
			    "productCode": "11111111-2222-4333-8444-555555555555"
			  },
			  "runCommand": { "fileName": "ToolboxLauncher.exe" },
			  "RunCommand": { "fileName": "Second.exe" }
			}
			""")]
		[InlineData("""
			{
			  "installer": {
			    "type": "msi",
			    "path": "ToolInstaller.msi",
			    "productCode": "11111111-2222-4333-8444-555555555555"
			  },
			  "runCommand": { "fileName": "ToolboxLauncher.exe" },
			  "installCommand": null
			}
			""")]
		public void InstallerDeclarationRejectsRawContractViolations(string manifestJson)
		{
			string packagePath = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(InstallerDeclarationRejectsRawContractViolations), Guid.NewGuid().ToString("N"));
			DirectoryReference packageDir = new DirectoryReference(packagePath);
			FileReference manifestFile = FileReference.Combine(packageDir, "Toolbox.json");
			try
			{
				Directory.CreateDirectory(packagePath);
				File.WriteAllBytes(Path.Combine(packagePath, "ToolInstaller.msi"), Array.Empty<byte>());
				File.WriteAllText(manifestFile.FullName, manifestJson);

				Assert.Throws<InvalidDataException>(() => MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));
			}
			finally
			{
				if (Directory.Exists(packagePath))
				{
					Directory.Delete(packagePath, true);
				}
			}
		}

		[Theory]
		[InlineData("{\"runCommand\":{\"fileName\":\"Legacy.exe\"}}")]
		public void InstallerDeclarationReturnsNullForLegacyFallbackRoots(string manifestJson)
		{
			WithInstallerPackage(nameof(InstallerDeclarationReturnsNullForLegacyFallbackRoots), manifestJson, (manifestFile, packageDir) =>
			{
				Assert.Null(MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));
			});
		}

		[Theory]
		[InlineData("{")]
		[InlineData("[]")]
		[InlineData("null")]
		public void InstallerDeclarationRejectsMalformedDocumentsAndNonObjectRoots(string manifestJson)
		{
			WithInstallerPackage(nameof(InstallerDeclarationRejectsMalformedDocumentsAndNonObjectRoots), manifestJson, (manifestFile, packageDir) =>
			{
				Assert.Throws<InvalidDataException>(() => MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));
			});
		}

		[Fact]
		public void ToolManifestJsonReportsMalformedJsonBeforeMsiValidation()
		{
			WithInstallerPackage(nameof(ToolManifestJsonReportsMalformedJsonBeforeMsiValidation), "{", (manifestFile, _) =>
			{
				JsonException exception = Assert.Throws<JsonException>(() => ToolManifestJson.Load(manifestFile));
				Assert.DoesNotContain("MSI installer manifest", exception.Message, StringComparison.Ordinal);
			});
		}

		[Fact]
		public void InstallerDeclarationReturnsNullForMissingExactManifest()
		{
			string packagePath = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(InstallerDeclarationReturnsNullForMissingExactManifest), Guid.NewGuid().ToString("N"));
			DirectoryReference packageDir = new DirectoryReference(packagePath);
			FileReference manifestFile = FileReference.Combine(packageDir, "Toolbox.json");
			FileReference incomingFile = FileReference.Combine(packageDir, "Toolbox.json.incoming");
			try
			{
				Directory.CreateDirectory(packagePath);
				File.WriteAllText(incomingFile.FullName, "{\"installer\":{}}");

				Assert.Null(MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));
			}
			finally
			{
				if (Directory.Exists(packagePath))
				{
					Directory.Delete(packagePath, true);
				}
			}
		}

		[Fact]
		public void InstallerDeclarationAcceptsCommentsAndTrailingCommas()
		{
			WithInstallerPackage(nameof(InstallerDeclarationAcceptsCommentsAndTrailingCommas), """
				{
				  // The manifest parser has the same legacy tolerance as ToolManifestJson.
				  "installer": {
				    "type": "msi",
				    "path": "ToolInstaller.msi",
				    "productCode": "11111111-2222-4333-8444-555555555555",
				  },
				  "runCommand": {
				    "fileName": "ToolboxLauncher.exe",
				  },
				}
				""", (manifestFile, packageDir) =>
			{
				MsiInstallerDeclaration declaration = Assert.IsType<MsiInstallerDeclaration>(MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));
				Assert.Equal("11111111-2222-4333-8444-555555555555", declaration.ProductCode);
			});
		}

		[Fact]
		public void InstallerDeclarationUsesExactIncomingFileWithoutMutation()
		{
			string packagePath = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(InstallerDeclarationUsesExactIncomingFileWithoutMutation), Guid.NewGuid().ToString("N"));
			DirectoryReference packageDir = new DirectoryReference(packagePath);
			FileReference incomingFile = FileReference.Combine(packageDir, "Toolbox.json.incoming");
			try
			{
				Directory.CreateDirectory(packagePath);
				File.WriteAllBytes(Path.Combine(packagePath, "ToolInstaller.msi"), Array.Empty<byte>());
				File.WriteAllText(incomingFile.FullName, """
					{
					  "installer": {
					    "type": "msi",
					    "path": "ToolInstaller.msi",
					    "productCode": "11111111-2222-4333-8444-555555555555"
					  },
					  "runCommand": { "fileName": "ToolboxLauncher.exe" }
					}
					""");
				string original = File.ReadAllText(incomingFile.FullName);

				MsiInstallerDeclaration declaration = Assert.IsType<MsiInstallerDeclaration>(MsiInstallerManifest.LoadIfPresent(incomingFile, packageDir));

				Assert.Equal(original, File.ReadAllText(incomingFile.FullName));
				Assert.Equal("ToolInstaller.msi", declaration.PackageFile.GetFileName());
			}
			finally
			{
				if (Directory.Exists(packagePath))
				{
					Directory.Delete(packagePath, true);
				}
			}
		}

		[Fact]
		public void ToolManifestJsonRejectsInvalidRootInstallerDeclaration()
		{
			WithInstallerPackage(nameof(ToolManifestJsonRejectsInvalidRootInstallerDeclaration), """
				{
				  "installer": {
				    "type": "MSI",
				    "path": "ToolInstaller.msi",
				    "productCode": "11111111-2222-4333-8444-555555555555"
				  },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" }
				}
				""", (manifestFile, _) =>
			{
				InvalidDataException exception = Assert.Throws<InvalidDataException>(() => ToolManifestJson.Load(manifestFile));
				Assert.DoesNotContain(manifestFile.FullName, exception.Message);
				Assert.Contains("invalid field 'installer.type'", exception.Message);
			});
		}

		[Fact]
		public void ToolManifestJsonDoesNotPromoteInvalidIncomingInstallerDeclaration()
		{
			string packagePath = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ToolManifestJsonDoesNotPromoteInvalidIncomingInstallerDeclaration), Guid.NewGuid().ToString("N"));
			DirectoryReference packageDir = new DirectoryReference(packagePath);
			FileReference manifestFile = FileReference.Combine(packageDir, "Toolbox.json");
			FileReference incomingFile = FileReference.Combine(packageDir, "Toolbox.json.incoming");
			string incomingContent = """
				{
				  "installer": {
				    "type": "MSI",
				    "path": "ToolInstaller.msi",
				    "productCode": "11111111-2222-4333-8444-555555555555"
				  },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" }
				}
				""";
			try
			{
				Directory.CreateDirectory(packagePath);
				File.WriteAllBytes(Path.Combine(packagePath, "ToolInstaller.msi"), Array.Empty<byte>());
				File.WriteAllText(incomingFile.FullName, incomingContent);

				InvalidDataException exception = Assert.Throws<InvalidDataException>(() => ToolManifestJson.Load(manifestFile));
				Assert.DoesNotContain(incomingFile.FullName, exception.Message);
				Assert.Contains("invalid field 'installer.type'", exception.Message);
				Assert.False(FileReference.Exists(manifestFile));
				Assert.Equal(incomingContent, File.ReadAllText(incomingFile.FullName));
			}
			finally
			{
				if (Directory.Exists(packagePath))
				{
					Directory.Delete(packagePath, true);
				}
			}
		}

		[Theory]
		[InlineData("Installer", "installer")]
		[InlineData("RunCommand", "runCommand")]
		[InlineData("runCommand", "runCommand")]
		public void InstallerDeclarationRejectsDuplicateOrNonCanonicalRootKeys(string duplicateKind, string expectedField)
		{
			string manifestJson = duplicateKind.Equals("installer", StringComparison.OrdinalIgnoreCase)
				? """
				  {
				    "installer": { "type": "msi", "path": "ToolInstaller.msi", "productCode": "11111111-2222-4333-8444-555555555555" },
				    "Installer": { "type": "msi", "path": "ToolInstaller.msi", "productCode": "11111111-2222-4333-5555-555555555555" },
				    "runCommand": { "fileName": "ToolboxLauncher.exe" }
				  }
				  """
				: duplicateKind == "RunCommand"
					? """
					  {
					    "installer": { "type": "msi", "path": "ToolInstaller.msi", "productCode": "11111111-2222-4333-8444-555555555555" },
					    "runCommand": { "fileName": "ToolboxLauncher.exe" },
					    "RunCommand": { "fileName": "Second.exe" }
					  }
					  """
					: """
					  {
					    "installer": { "type": "msi", "path": "ToolInstaller.msi", "productCode": "11111111-2222-4333-8444-555555555555" },
					    "runCommand": { "fileName": "ToolboxLauncher.exe" },
					    "runCommand": { "fileName": "Second.exe" }
					  }
					  """;

			AssertInstallerFailure(nameof(InstallerDeclarationRejectsDuplicateOrNonCanonicalRootKeys), manifestJson, expectedField);
		}

		[Theory]
		[InlineData("installCommand")]
		[InlineData("InstallCommand")]
		[InlineData("updateCommand")]
		[InlineData("UpdateCommand")]
		[InlineData("uninstallCommand")]
		[InlineData("UninstallCommand")]
		public void InstallerDeclarationRejectsExplicitLifecycleCommands(string propertyName)
		{
			string manifestJson = $$"""
				{
				  "installer": { "type": "msi", "path": "ToolInstaller.msi", "productCode": "11111111-2222-4333-8444-555555555555" },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" },
				  "{{propertyName}}": null
				}
				""";

			string expectedField = propertyName.StartsWith("install", StringComparison.OrdinalIgnoreCase)
				? "installCommand"
				: propertyName.StartsWith("update", StringComparison.OrdinalIgnoreCase)
					? "updateCommand"
					: "uninstallCommand";
			AssertInstallerFailure(nameof(InstallerDeclarationRejectsExplicitLifecycleCommands), manifestJson, expectedField);
		}

		[Theory]
		[InlineData("MSI")]
		[InlineData("Msi")]
		[InlineData("msi ")]
		public void InstallerDeclarationRequiresLowercaseMsiType(string installerType)
		{
			string manifestJson = $$"""
				{
				  "installer": { "type": "{{installerType}}", "path": "ToolInstaller.msi", "productCode": "11111111-2222-4333-8444-555555555555" },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" }
				}
				""";

			AssertInstallerFailure(nameof(InstallerDeclarationRequiresLowercaseMsiType), manifestJson, "installer.type");
		}

		[Theory]
		[InlineData("unexpected", "installer.unexpected")]
		[InlineData("Type", "installer.type")]
		[InlineData("TYPE", "installer.type")]
		[InlineData("type", "installer.type")]
		[InlineData("Path", "installer.path")]
		[InlineData("ProductCode", "installer.productCode")]
		public void InstallerDeclarationRejectsUnknownDuplicateOrNonCanonicalInstallerKeys(string extraPropertyName, string expectedField)
		{
			string manifestJson = extraPropertyName == "type"
				? """
				  {
				    "installer": {
				      "type": "msi",
				      "Type": "msi",
				      "path": "ToolInstaller.msi",
				      "productCode": "11111111-2222-4333-8444-555555555555"
				    },
				    "runCommand": { "fileName": "ToolboxLauncher.exe" }
				  }
				  """
				: extraPropertyName == "unexpected"
					? """
					  {
					    "installer": {
					      "type": "msi",
					      "path": "ToolInstaller.msi",
					      "productCode": "11111111-2222-4333-8444-555555555555",
					      "unexpected": true
					    },
					    "runCommand": { "fileName": "ToolboxLauncher.exe" }
					  }
					  """
					: $$"""
					  {
					    "installer": {
					      "type": "msi",
					      "{{extraPropertyName}}": "ToolInstaller.msi",
					      "path": "ToolInstaller.msi",
					      "productCode": "11111111-2222-4333-8444-555555555555"
					    },
					    "runCommand": { "fileName": "ToolboxLauncher.exe" }
					  }
					  """;

			AssertInstallerFailure(nameof(InstallerDeclarationRejectsUnknownDuplicateOrNonCanonicalInstallerKeys), manifestJson, expectedField);
		}

		[Theory]
		[InlineData("")]
		[InlineData(" ")]
		[InlineData("not-a-guid")]
		[InlineData("00000000-0000-0000-0000-000000000000")]
		[InlineData("{11111111-2222-4333-8444-555555555555} extra")]
		public void InstallerDeclarationRejectsMalformedProductCodes(string productCode)
		{
			string manifestJson = $$"""
				{
				  "installer": { "type": "msi", "path": "ToolInstaller.msi", "productCode": "{{productCode}}" },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" }
				}
				""";

			AssertInstallerFailure(nameof(InstallerDeclarationRejectsMalformedProductCodes), manifestJson, "installer.productCode");
		}

		[Theory]
		[InlineData("")]
		[InlineData(" ")]
		[InlineData("../ToolInstaller.msi")]
		[InlineData("folder/../ToolInstaller.msi")]
		[InlineData("folder\\ToolInstaller.msi")]
		[InlineData("/ToolInstaller.msi")]
		[InlineData("C:/ToolInstaller.msi")]
		[InlineData("ToolInstaller.exe")]
		[InlineData("ToolInstaller.MSI")]
		[InlineData("Missing.msi")]
		public void InstallerDeclarationRejectsInvalidPackagePaths(string installerPath)
		{
			string jsonPath = installerPath.Replace("\\", "\\\\", StringComparison.Ordinal);
			string manifestJson = $$"""
				{
				  "installer": { "type": "msi", "path": "{{jsonPath}}", "productCode": "11111111-2222-4333-8444-555555555555" },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" }
				}
				""";

			AssertInstallerFailure(nameof(InstallerDeclarationRejectsInvalidPackagePaths), manifestJson, "installer.path");
		}

		[Fact]
		public void InstallerDeclarationRejectsDirectoryNamedToolInstallerMsi()
		{
			WithInstallerPackage(nameof(InstallerDeclarationRejectsDirectoryNamedToolInstallerMsi), """
				{
				  "installer": { "type": "msi", "path": "ToolInstaller.msi", "productCode": "11111111-2222-4333-8444-555555555555" },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" }
				}
				""", (manifestFile, packageDir) =>
			{
				string packagePath = Path.Combine(packageDir.FullName, "ToolInstaller.msi");
				File.Delete(packagePath);
				Directory.CreateDirectory(packagePath);

				InvalidDataException exception = Assert.Throws<InvalidDataException>(() => MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));
				Assert.Contains("invalid field 'installer.path'", exception.Message);
			});
		}

		[Theory]
		[InlineData("{\"runCommand\":{}}", "runCommand.fileName")]
		[InlineData("{\"runCommand\":{\"fileName\":\"\"}}", "runCommand.fileName")]
		[InlineData("{\"runCommand\":{\"fileName\":\"   \"}}", "runCommand.fileName")]
		[InlineData("{\"runCommand\":{\"FileName\":\"ToolboxLauncher.exe\"}}", "runCommand.fileName")]
		[InlineData("{\"runCommand\":{\"fileName\":\"ToolboxLauncher.exe\",\"FileName\":\"Second.exe\"}}", "runCommand.fileName")]
		[InlineData("{\"runCommand\":[]}", "runCommand")]
		[InlineData("{\"runCommand\":[null]}", "runCommand")]
		[InlineData("{\"runCommand\":[{\"fileName\":\"ToolboxLauncher.exe\"},{}]}", "runCommand.fileName")]
		[InlineData("{\"runCommand\":[{\"fileName\":\"   \"}]}", "runCommand.fileName")]
		[InlineData("{\"runCommand\":\"ToolboxLauncher.exe\"}", "runCommand")]
		public void InstallerDeclarationRequiresCanonicalNonWhitespaceFileNameOnEveryLeaf(string runCommandJson, string expectedField)
		{
			using JsonDocument runCommandDocument = JsonDocument.Parse(runCommandJson);
			string runCommand = runCommandDocument.RootElement.GetProperty("runCommand").GetRawText();
			string manifestJson = "{\n"
				+ "  \"installer\": { \"type\": \"msi\", \"path\": \"ToolInstaller.msi\", \"productCode\": \"11111111-2222-4333-8444-555555555555\" },\n"
				+ "  \"runCommand\": " + runCommand + "\n"
				+ "}";

			AssertInstallerFailure(nameof(InstallerDeclarationRequiresCanonicalNonWhitespaceFileNameOnEveryLeaf), manifestJson, expectedField);
		}

		[Theory]
		[InlineData("{\"arguments\":\"not-an-array\"}", "runCommand.arguments")]
		[InlineData("{\"arguments\":[null]}", "$.runCommand")]
		[InlineData("{\"workingDirectory\":false}", "runCommand.workingDirectory")]
		[InlineData("{\"workspaceTool\":\"true\"}", "runCommand.workspaceTool")]
		[InlineData("{\"requiredProjectPaths\":[null]}", "$.runCommand")]
		public void InstallerDeclarationWrapsTypedRunCommandErrors(string invalidProperties, string expectedField)
		{
			using JsonDocument invalidCommand = JsonDocument.Parse(invalidProperties);
			string runCommand = invalidCommand.RootElement.GetRawText().TrimEnd('}') + ",\"fileName\":\"ToolboxLauncher.exe\"}";
			string manifestJson = "{\n"
				+ "  \"installer\": { \"type\": \"msi\", \"path\": \"ToolInstaller.msi\", \"productCode\": \"11111111-2222-4333-8444-555555555555\" },\n"
				+ "  \"runCommand\": " + runCommand + "\n"
				+ "}";
			AssertInstallerFailure(nameof(InstallerDeclarationWrapsTypedRunCommandErrors), manifestJson, expectedField);
		}

		[Theory]
		[InlineData("type", "123", "installer.type")]
		[InlineData("path", "false", "installer.path")]
		[InlineData("productCode", "[]", "installer.productCode")]
		public void InstallerDeclarationReportsTypedInstallerFields(string propertyName, string propertyValue, string expectedField)
		{
			string typeValue = propertyName == "type" ? propertyValue : "\"msi\"";
			string pathValue = propertyName == "path" ? propertyValue : "\"ToolInstaller.msi\"";
			string productCodeValue = propertyName == "productCode" ? propertyValue : "\"11111111-2222-4333-8444-555555555555\"";
			string manifestJson = $$"""
				{
				  "installer": {
				    "type": {{typeValue}},
				    "path": {{pathValue}},
				    "productCode": {{productCodeValue}}
				  },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" }
				}
				""";

			AssertInstallerFailure(nameof(InstallerDeclarationReportsTypedInstallerFields), manifestJson, expectedField);
		}

		[Fact]
		public void InstallerDeclarationWrapsUnknownRootPropertyAsInvalidData()
		{
			AssertInstallerFailure(nameof(InstallerDeclarationWrapsUnknownRootPropertyAsInvalidData), """
				{
				  "installer": { "type": "msi", "path": "ToolInstaller.msi", "productCode": "11111111-2222-4333-8444-555555555555" },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" },
				  "unexpected": true
				}
				""", "$.unexpected");
		}

		[Fact]
		public void InstallerDeclarationPreservesPunctuationInUnknownRootProperty()
		{
			AssertInstallerFailure(nameof(InstallerDeclarationPreservesPunctuationInUnknownRootProperty), """
				{
				  "installer": { "type": "msi", "path": "ToolInstaller.msi", "productCode": "11111111-2222-4333-8444-555555555555" },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" },
				  "owner'sField": true
				}
				""", "$['owner'sField']");
		}

		[Fact]
		public void InstallerDeclarationWrapsTypedLegacyRootFieldAsInvalidData()
		{
			AssertInstallerFailure(nameof(InstallerDeclarationWrapsTypedLegacyRootFieldAsInvalidData), """
				{
				  "installer": { "type": "msi", "path": "ToolInstaller.msi", "productCode": "11111111-2222-4333-8444-555555555555" },
				  "runCommand": { "fileName": "ToolboxLauncher.exe" },
				  "manualInstall": "true"
				}
				""", "$.manualInstall");
		}

		[Fact]
		public void InstallerDeclarationWrapsUnknownRunCommandFieldAsInvalidData()
		{
			AssertInstallerFailure(nameof(InstallerDeclarationWrapsUnknownRunCommandFieldAsInvalidData), """
				{
				  "installer": { "type": "msi", "path": "ToolInstaller.msi", "productCode": "11111111-2222-4333-8444-555555555555" },
				  "runCommand": { "fileName": "ToolboxLauncher.exe", "children": [] }
				}
				""", "$.runCommand");
		}

		private static void AssertInstallerFailure(string testName, string manifestJson, string expectedField)
		{
			WithInstallerPackage(testName, manifestJson, (manifestFile, packageDir) =>
			{
				InvalidDataException exception = Assert.Throws<InvalidDataException>(() => MsiInstallerManifest.LoadIfPresent(manifestFile, packageDir));
				Assert.DoesNotContain(manifestFile.FullName, exception.Message);
				Assert.Contains($"invalid field '{expectedField}'", exception.Message);
			});
		}

		private static void WithInstallerPackage(string testName, string manifestJson, Action<FileReference, DirectoryReference> action)
		{
			string packagePath = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", testName, Guid.NewGuid().ToString("N"));
			DirectoryReference packageDir = new DirectoryReference(packagePath);
			FileReference manifestFile = FileReference.Combine(packageDir, "Toolbox.json");
			try
			{
				Directory.CreateDirectory(packagePath);
				File.WriteAllBytes(Path.Combine(packagePath, "ToolInstaller.msi"), Array.Empty<byte>());
				File.WriteAllText(manifestFile.FullName, manifestJson);
				action(manifestFile, packageDir);
			}
			finally
			{
				if (Directory.Exists(packagePath))
				{
					Directory.Delete(packagePath, true);
				}
			}
		}
	}
}
