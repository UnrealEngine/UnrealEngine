// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection("Sentry")]
	public class ExternalCatalogProfileTests
	{
		internal static DeploySettings ReadProfile(string profile)
		{
			string relativePath = profile == "public"
				? Path.Combine("Engine", "Source", "Programs", "UnrealToolbox", "Deploy.json")
				: Path.Combine("Engine", "Restricted", "NotForLicensees", "Source", "Programs", "UnrealToolbox", profile);
			DirectoryInfo? directory = new DirectoryInfo(AppContext.BaseDirectory);
			while (directory != null)
			{
				string path = Path.Combine(directory.FullName, relativePath);
				if (File.Exists(path))
				{
					return Assert.IsType<DeploySettings>(JsonSerializer.Deserialize<DeploySettings>(File.ReadAllText(path), ToolManifestJson.DeserializerOptions));
				}
				directory = directory.Parent;
			}
			Assert.SkipWhen(profile != "public", "Internal deployment profiles require the NotForLicensees source.");
			throw new FileNotFoundException("External catalog validation requires the deployment profile source.", relativePath);
		}

		[Theory]
		[InlineData("public", 7)]
		[InlineData("Deploy.json", 9)]
		[InlineData("Deploy.PreRelease.json", 9)]
		public async Task ExternalProfilesLoadThroughTheProductionMarketplaceWithOwnerLifecycle(string profile, int count)
		{
			using ToolOwnedWindowsEnvironment environment = new ToolOwnedWindowsEnvironment();
			DeploySettings settings = ReadProfile(profile);
			ToolboxToolMarketplace marketplace = new ToolboxToolMarketplace(settings, NullLogger<ToolboxToolMarketplace>.Instance, () => true);
			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.True(marketplace.LastRefreshWasAuthoritative);
			MarketplaceTool[] external = tools.Where(tool => tool.ToolOwnedIntegration?.ReadDescriptor().ExternalInstallation?.SourceName == "External").ToArray();
			Assert.Equal(count, external.Length);
			Assert.DoesNotContain(external, tool => tool.Id.ToString() == "external-globalprotect-legacy");
			Assert.Equal(count, external.Select(tool => tool.Id).Distinct().Count());
			Assert.All(external, tool =>
			{
				ToolOwnedToolDescriptor descriptor = tool.ToolOwnedIntegration!.ReadDescriptor();
				Assert.StartsWith("external-", descriptor.Id, StringComparison.Ordinal);
				Assert.Equal("tool", descriptor.LifecycleOwner);
				Assert.Equal("windows", descriptor.Platform);
				Assert.NotNull(descriptor.ExternalInstallation);
				Assert.NotEqual(descriptor.InstallCommand != null, descriptor.ExternalInstallation.SetupUrl != null);
				Assert.NotNull(descriptor.ExternalInstallation.ManagementUrl);
				Assert.Null(descriptor.UninstallCommand);
				Assert.Null(tool.LatestDeployment);
				Assert.Null(tool.CurrentDeployment);
				Assert.Null(tool.MsiProductId);
			});
			Assert.Empty(await new ToolboxToolMarketplace(settings, NullLogger<ToolboxToolMarketplace>.Instance, () => false).GetToolsAsync(CancellationToken.None));
		}

		[Fact]
		public void PublicProfileUsesOwnerPagesAndContainsNoInternalFeedOrEntitlementDetails()
		{
			ToolOwnedToolDescriptor[] tools = ReadDescriptors("public");
			Assert.All(tools, tool => Assert.Null(tool.InstallCommand));
			string content = JsonSerializer.Serialize(tools, ToolManifestJson.SerializerOptions);
			Assert.DoesNotContain("epicgames", content, StringComparison.OrdinalIgnoreCase);
			Assert.DoesNotContain("sailpoint", content, StringComparison.OrdinalIgnoreCase);
			Assert.DoesNotContain("artpipe", content, StringComparison.OrdinalIgnoreCase);
		}

		[Theory]
		[InlineData("Deploy.json")]
		[InlineData("Deploy.PreRelease.json")]
		public void InternalInstallsPinTheExactItPackageAndSourceWithoutFallbackOrChecksumBypass(string profile)
		{
			Dictionary<string, string> packages = new Dictionary<string, string>
			{
				["ffmpeg"] = "8.0.0",
				["deadline"] = "10.3.0.15",
			};
			ToolOwnedToolDescriptor[] tools = ReadDescriptors(profile);
			ToolCommand[] commands = tools.Select(tool => tool.InstallCommand).OfType<ToolCommand>().ToArray();
			Assert.Equal(packages.Count, commands.Length);
			foreach ((string package, string version) in packages)
			{
				ToolCommand command = Assert.Single(commands, command => command.Arguments!.Last().Contains("'" + package + "'", StringComparison.Ordinal));
				Assert.Equal(@"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe", command.FileName);
				Assert.Equal(new[] { "-NoProfile", "-Command" }, command.Arguments!.Take(2));
				string script = command.Arguments!.Last();
				Assert.Contains("'--version=" + version + "'", script, StringComparison.Ordinal);
				Assert.Contains("'--source=https://epicgamesedgeusnv1.jfrog.io/artifactory/api/nuget/it-chocolatey'", script, StringComparison.Ordinal);
				Assert.Contains("-Verb RunAs -Wait -PassThru", script, StringComparison.Ordinal);
				Assert.Contains("exit $ownerProcess.ExitCode", script, StringComparison.Ordinal);
				Assert.DoesNotContain("--force", script, StringComparison.OrdinalIgnoreCase);
				Assert.DoesNotContain("ignore-checksums", script, StringComparison.OrdinalIgnoreCase);
				Assert.DoesNotContain("allow-empty-checksums", script, StringComparison.OrdinalIgnoreCase);
				Assert.DoesNotContain("iex", script, StringComparison.OrdinalIgnoreCase);
				Assert.DoesNotContain("catch", script, StringComparison.OrdinalIgnoreCase);
			}
			Assert.Subset(tools.Select(tool => tool.Id).ToHashSet(StringComparer.Ordinal), ReadDescriptors("public").Select(tool => tool.Id).ToHashSet(StringComparer.Ordinal));
		}

		[Theory]
		[InlineData("Deploy.json")]
		[InlineData("Deploy.PreRelease.json")]
		public void PackagesThatForceStopSharedInstallerProcessesUseOwnerSetupPages(string profile)
		{
			string[] ownerPageIds = { "external-perforce-p4v", "external-maya-2025", "external-3dsmax-2025", "external-twingate" };
			ToolOwnedToolDescriptor[] tools = ReadDescriptors(profile);
			foreach (string id in ownerPageIds)
			{
				ToolOwnedToolDescriptor tool = Assert.Single(tools, tool => tool.Id == id);
				Assert.Null(tool.InstallCommand);
				Assert.Equal(Assert.Single(ReadDescriptors("public"), tool => tool.Id == id).ExternalInstallation!.SetupUrl,
					tool.ExternalInstallation!.SetupUrl);
				Assert.NotNull(tool.RunCommand);
			}
		}

		[Fact]
		public async Task MissingBundledIconLeavesAnOtherwiseValidToolAvailable()
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create("without-bundled-artwork");
			DeploySettings settings = new DeploySettings { ToolOwnedTools = ToolOwnedDescriptorFixture.Section(descriptor) };
			ToolboxToolMarketplace marketplace = new ToolboxToolMarketplace(settings, NullLogger<ToolboxToolMarketplace>.Instance, () => true);
			MarketplaceTool tool = Assert.Single(await marketplace.GetToolsAsync(CancellationToken.None));
			Assert.True(marketplace.LastRefreshWasAuthoritative);
			Assert.NotNull(tool.ToolOwnedIntegration);
			Assert.Null(tool.IconData);
		}

		static ToolOwnedToolDescriptor[] ReadDescriptors(string profile)
			=> ReadProfile(profile).ToolOwnedTools!.Value.EnumerateArray()
				.Select(entry => entry.Deserialize<ToolOwnedToolDescriptor>(ToolManifestJson.DeserializerOptions)!)
				.Where(tool => tool.ExternalInstallation?.SourceName == "External").ToArray();

		[Theory]
		[InlineData("Deploy.json", "windows")]
		[InlineData("Deploy.PreRelease.json", "windows")]
		[InlineData("Deploy.Mac.json", "macos")]
		[InlineData("Deploy.Mac.PreRelease.json", "macos")]
		public async Task FixedAiHostProfilesDeclareAllElevenVersionedAdaptersWithoutReplacementCommands(string profile, string platform)
		{
			using ToolOwnedWindowsEnvironment environment = new ToolOwnedWindowsEnvironment();
			DeploySettings settings = ReadProfile(profile);
			ToolboxToolMarketplace marketplace = new ToolboxToolMarketplace(settings, NullLogger<ToolboxToolMarketplace>.Instance, () => platform == "windows", () => platform == "macos");
			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);
			ToolOwnedToolDescriptor[] adapters = tools.Select(tool => tool.ToolOwnedIntegration!.ReadDescriptor()).Where(descriptor => descriptor.ContractVersion == 2).ToArray();
			Assert.True(marketplace.LastRefreshWasAuthoritative);
			Assert.Equal(11, adapters.Length);
			Assert.Equal(new[] { "antigravity", "chatgpt", "chatgpt-classic", "claude-code", "claude-desktop", "codex", "copilot-cli", "cursor", "gateway", "opencode", "wispr-flow" },
				adapters.Select(descriptor => descriptor.ExternalInstallation!.AdapterId).OrderBy(id => id, StringComparer.Ordinal));
			Assert.All(adapters, descriptor =>
			{
				Assert.Equal(platform, descriptor.Platform);
				Assert.Null(descriptor.InstallCommand);
				Assert.Null(descriptor.UpdateCommand);
				Assert.Null(descriptor.UninstallCommand);
				Assert.Empty(descriptor.ExternalInstallation!.ExecutablePath);
				Assert.True(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).IsValid);
			});
			ToolOwnedToolDescriptor claude = Assert.Single(adapters, descriptor => descriptor.Id == "external-claude-code");
			Assert.Contains("claude.ai", claude.ExternalInstallation!.SetupUrl, StringComparison.Ordinal);
			Assert.Equal("https://claude.ai/download", claude.ExternalInstallation.ManagementUrl);
			ToolOwnedToolDescriptor chatgpt = Assert.Single(adapters, descriptor => descriptor.Id == "external-chatgpt");
			ToolOwnedToolDescriptor classic = Assert.Single(adapters, descriptor => descriptor.Id == "external-chatgpt-classic");
			Assert.Equal("ChatGPT", chatgpt.Name);
			Assert.Equal("ChatGPT Classic", classic.Name);
			Assert.Equal("chatgpt", chatgpt.ExternalInstallation!.AdapterId);
			Assert.Equal("chatgpt-classic", classic.ExternalInstallation!.AdapterId);
			Assert.Equal("ChatGPT", chatgpt.RunCommand!.FileName);
			Assert.Equal("ChatGPT Classic", classic.RunCommand!.FileName);
			Assert.Equal(platform == "windows" ? "https://apps.microsoft.com/detail/9nt1r1c2hh7j" : "https://openai.com/chatgpt/desktop/", classic.ExternalInstallation.SetupUrl);
		}

		[Theory]
		[InlineData("Deploy.json")]
		[InlineData("Deploy.PreRelease.json")]
		[InlineData("Deploy.Mac.json")]
		[InlineData("Deploy.Mac.PreRelease.json")]
		public void AutomaticHostSourceApprovalsAreExplicitAndMatchTheReviewedFixedCatalog(string profile)
		{
			DeploySettings settings = ReadProfile(profile);
			string[] fixedIds = settings.ToolOwnedTools!.Value.EnumerateArray()
				.Select(entry => entry.Deserialize<ToolOwnedToolDescriptor>(ToolManifestJson.DeserializerOptions)!)
				.Where(descriptor => descriptor.ContractVersion == 2).Select(descriptor => descriptor.Id).OrderBy(id => id, StringComparer.Ordinal).ToArray();
			Assert.True(settings.ToolUpdates.AutoUpdateEnabled);
			Assert.NotEmpty(fixedIds);
			Assert.Equal(fixedIds, settings.ToolUpdates.AutoUpdateAllowed.Keys.OrderBy(id => id, StringComparer.Ordinal));
			Assert.All(settings.ToolUpdates.AutoUpdateAllowed.Values, value => Assert.True(value));
		}
	}
}
