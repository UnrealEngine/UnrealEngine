// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Text.Json;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class DeployProfileTests
	{
		static readonly JsonSerializerOptions s_jsonSerializerOptions = new JsonSerializerOptions
		{
			PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
			PropertyNameCaseInsensitive = true,
			AllowTrailingCommas = true,
		};

		[Fact]
		public void PublicDeployProfileDoesNotContainEpicInternalConfig()
		{
			FileInfo deployProfile = FindRepositoryFile("Engine", "Source", "Programs", "UnrealToolbox", "Deploy.json");
			string content = File.ReadAllText(deployProfile.FullName);
			DeploySettings settings = JsonSerializer.Deserialize<DeploySettings>(content, s_jsonSerializerOptions)!;

			Assert.True(settings.HordeAgent.Enabled);
			Assert.True(settings.HordeProxy.Enabled);
			Assert.True(settings.HordeMarketplace.Enabled);
			Assert.True(settings.GitHubMarketplace.Enabled);
			Assert.Equal(String.Empty, settings.GitHubMarketplace.DefaultServerUrl);
			Assert.Equal(String.Empty, settings.Horde.DefaultServerUrl);
			Assert.False(settings.UnrealGameSyncMarketplace.Enabled);
			Assert.Equal("unreal-toolbox", settings.SelfUpdate.ToolId);
			Assert.Equal(String.Empty, settings.SelfUpdate.LinuxToolId);
			Assert.False(settings.Telemetry.Enabled);
			Assert.Equal("dev", settings.Telemetry.BuildChannel);
			Assert.Equal(String.Empty, settings.Telemetry.EndpointUrl);
			Assert.Empty(settings.ToolExtensions.Hosts);
			Assert.Empty(settings.ToolExtensions.Sources);
		}

		[Theory]
		[InlineData("Deploy.json")]
		[InlineData("Deploy.Mac.json")]
		public void PublicAndMacProfilesDoNotEnableSentry(string fileName)
		{
			FileInfo deployProfile = FindRepositoryFile("Engine", "Source", "Programs", "UnrealToolbox", fileName);
			DeploySettings settings = JsonSerializer.Deserialize<DeploySettings>(File.ReadAllText(deployProfile.FullName), s_jsonSerializerOptions)!;

			Assert.False(settings.Sentry?.Enabled ?? false);
			Assert.False(settings.Sentry?.LogsEnabled ?? false);
			Assert.True(String.IsNullOrEmpty(settings.Sentry?.Dsn));
		}

		[Theory]
		[InlineData("Deploy.json")]
		[InlineData("Deploy.PreRelease.json")]
		[InlineData("Deploy.Mac.PreRelease.json")]
		[InlineData("Deploy.Mac.json")]
		public void InternalProfilesConfigureToolboxSentry(string fileName)
		{
			FileInfo? deployProfile = TryFindRepositoryFile("Engine", "Restricted", "NotForLicensees", "Source", "Programs", "UnrealToolbox", fileName);
			if (deployProfile == null)
			{
				return;
			}

			DeploySettings settings = JsonSerializer.Deserialize<DeploySettings>(File.ReadAllText(deployProfile.FullName), s_jsonSerializerOptions)!;
			SentryDeploySettings sentry = Assert.IsType<SentryDeploySettings>(settings.Sentry);

			Assert.True(sentry.Enabled);
			Assert.True(Uri.TryCreate(sentry.Dsn, UriKind.Absolute, out Uri? dsn));
			Assert.Equal(Uri.UriSchemeHttps, dsn.Scheme);
			Assert.False(String.IsNullOrWhiteSpace(dsn.UserInfo));
			Assert.True(sentry.SendDefaultPii);
			Assert.False(sentry.DryRun);
			Assert.True(sentry.LogsEnabled);
			Assert.True(sentry.TracingEnabled);
			Assert.Equal(0.1, sentry.TracesSampleRate);
		}

		[Fact]
		public void InternalDeployProfileEnablesDataRouterForReleaseWhenAvailable()
		{
			FileInfo? deployProfile = TryFindRepositoryFile("Engine", "Restricted", "NotForLicensees", "Source", "Programs", "UnrealToolbox", "Deploy.json");
			if (deployProfile == null)
			{
				return;
			}

			string content = File.ReadAllText(deployProfile.FullName);
			DeploySettings settings = JsonSerializer.Deserialize<DeploySettings>(content, s_jsonSerializerOptions)!;

			Assert.True(settings.HordeAgent.Enabled);
			Assert.True(settings.HordeProxy.Enabled);
			Assert.True(settings.HordeMarketplace.Enabled);
			Assert.True(settings.GitHubMarketplace.Enabled);
			Assert.StartsWith("https://", settings.GitHubMarketplace.DefaultServerUrl, StringComparison.OrdinalIgnoreCase);
			Assert.StartsWith("https://", settings.Horde.DefaultServerUrl, StringComparison.OrdinalIgnoreCase);
			Assert.False(settings.UnrealGameSyncMarketplace.Enabled);
			Assert.Equal("unreal-toolbox", settings.SelfUpdate.ToolId);
			Assert.Equal("unreal-toolbox-linux", settings.SelfUpdate.LinuxToolId);
			Assert.True(settings.Telemetry.Enabled);
			Assert.False(settings.Telemetry.DryRun);
			Assert.Equal("internal", settings.Telemetry.Audience);
			bool hasAbsoluteEndpoint = Uri.TryCreate(settings.Telemetry.EndpointUrl, UriKind.Absolute, out Uri? endpoint);
			Assert.True(hasAbsoluteEndpoint);
			Uri endpointUri = Assert.IsType<Uri>(endpoint);
			Assert.Equal(Uri.UriSchemeHttps, endpointUri.Scheme);
			Assert.Equal("release", settings.Telemetry.BuildChannel);
		}

		[Fact]
		public void InternalPreReleaseDeployProfileUsesPreReleaseChannel()
		{
			FileInfo? deployProfile = TryFindRepositoryFile("Engine", "Restricted", "NotForLicensees", "Source", "Programs", "UnrealToolbox", "Deploy.PreRelease.json");
			if (deployProfile == null)
			{
				return;
			}

			string content = File.ReadAllText(deployProfile.FullName);
			DeploySettings settings = JsonSerializer.Deserialize<DeploySettings>(content, s_jsonSerializerOptions)!;

			Assert.True(settings.UnrealGameSyncMarketplace.Enabled);
			Assert.Equal("unreal-toolbox-prerelease", settings.SelfUpdate.ToolId);
			// There is no Linux pre-release build, so a pre-release profile must not update a Linux install to the release one.
			Assert.Equal(String.Empty, settings.SelfUpdate.LinuxToolId);
			Assert.Equal("pre-release", settings.Telemetry.BuildChannel);
			Assert.NotEmpty(settings.ToolExtensions.Hosts);
			Assert.NotEmpty(settings.ToolExtensions.Sources);
		}

		[Theory]
		[InlineData("Deploy.json")]
		[InlineData("Deploy.PreRelease.json")]
		public void InternalDeployProfileConfiguresToolExtensionHosts(string fileName)
		{
			FileInfo? deployProfile = TryFindRepositoryFile("Engine", "Restricted", "NotForLicensees", "Source", "Programs", "UnrealToolbox", fileName);
			if (deployProfile == null)
			{
				return;
			}

			string content = File.ReadAllText(deployProfile.FullName);
			DeploySettings settings = JsonSerializer.Deserialize<DeploySettings>(content, s_jsonSerializerOptions)!;

			Assert.NotEmpty(settings.ToolExtensions.Hosts);
			ToolExtensionHostRegistry registry = ToolExtensionHostRegistry.Create(settings.ToolExtensions);
			Assert.Equal(settings.ToolExtensions.Hosts.Count, registry.Hosts.Count);
			Assert.Equal(new[] { "claudeCode", "codex", "copilotVSCode", "opencode", "vscode" }, registry.Hosts.Select(host => host.Host).Order(StringComparer.Ordinal));
			foreach (ToolExtensionHostDeploySettings host in settings.ToolExtensions.Hosts)
			{
				Assert.False(String.IsNullOrWhiteSpace(host.Host));
				Assert.False(String.IsNullOrWhiteSpace(host.DisplayName));
				if (host.Icon != null)
				{
					Assert.Equal("associatedCommand", host.Icon.Type);
					Assert.NotEmpty(host.Icon.Commands);
				}
				Assert.NotNull(host.Adapter);
				Assert.Equal("command", host.Adapter!.Type);
				Assert.NotEmpty(host.Adapter.SupportedKinds);
				Assert.NotEmpty(host.Adapter.Commands);
				Assert.NotNull(host.Adapter.Query);
				Assert.NotNull(host.Adapter.Install);
				Assert.All(host.Adapter.InstallTargets, target => Assert.Contains(target.Kind, host.Adapter.SupportedKinds));
			}
		}

		[Theory]
		[InlineData("Deploy.json", "claudeCode", "claudePlugin")]
		[InlineData("Deploy.PreRelease.json", "claudeCode", "claudePlugin")]
		[InlineData("Deploy.json", "codex", "agentPlugin")]
		[InlineData("Deploy.PreRelease.json", "codex", "agentPlugin")]
		[InlineData("Deploy.json", "copilotVSCode", "agentPlugin")]
		[InlineData("Deploy.PreRelease.json", "copilotVSCode", "agentPlugin")]
		[InlineData("Deploy.json", "opencode", "skillPackage")]
		[InlineData("Deploy.PreRelease.json", "opencode", "skillPackage")]
		public void InternalDeployProfileConfiguresRemoteToolExtensionSource(string fileName, string sourceHost, string kind)
		{
			FileInfo? deployProfile = TryFindRepositoryFile("Engine", "Restricted", "NotForLicensees", "Source", "Programs", "UnrealToolbox", fileName);
			if (deployProfile == null)
			{
				return;
			}

			string content = File.ReadAllText(deployProfile.FullName);
			DeploySettings settings = JsonSerializer.Deserialize<DeploySettings>(content, s_jsonSerializerOptions)!;

			Assert.Equal(4, settings.ToolExtensions.Sources.Count);
			Assert.Equal(4, settings.ToolExtensions.Sources.Select(item => item.Name).Distinct(StringComparer.Ordinal).Count());
			ToolExtensionSourceDeploySettings source = Assert.Single(settings.ToolExtensions.Sources, item => item.Host == sourceHost);
			Assert.True(source.Enabled);
			Assert.Equal("pluginMarketplaceJson", source.Type);
			Assert.False(String.IsNullOrWhiteSpace(source.Name));
			Assert.True(Uri.TryCreate(source.Url, UriKind.Absolute, out Uri? sourceUri));
			Assert.Equal(Uri.UriSchemeHttps, sourceUri.Scheme);
			Assert.EndsWith(".json", sourceUri.AbsolutePath, StringComparison.Ordinal);
			Assert.Equal(kind, source.Kind);
			Assert.Equal("install", source.Management);
			ToolExtensionHostDeploySettings host = Assert.Single(settings.ToolExtensions.Hosts, item => item.Host == source.Host);
			Assert.NotNull(host.Adapter);
			Assert.Contains(source.Kind, host.Adapter!.SupportedKinds);
			if (kind == "skillPackage")
			{
				Assert.Equal("opencode", host.Adapter.SkillAgent);
				Assert.Equal("user", source.Parameters["scope"]);
				return;
			}
			Assert.False(String.IsNullOrWhiteSpace(source.Parameters["marketplaceName"]));
			// Catalog discovery and host registration use different endpoints.
			string marketplaceUrl = source.Parameters["marketplaceUrl"];
			Assert.True(Uri.TryCreate(marketplaceUrl, UriKind.Absolute, out Uri? marketplaceUri));
			Assert.Equal(Uri.UriSchemeHttps, marketplaceUri.Scheme);
			Assert.EndsWith(".git", marketplaceUri.AbsolutePath, StringComparison.Ordinal);
			Assert.NotEqual(source.Url, marketplaceUrl);

			Assert.Contains(host.Adapter.InstallTargets, x => x.Kind == source.Kind);
			Assert.NotNull(host.Adapter.Install);
			Assert.Equal(marketplaceUrl, host.Adapter.Parameters["marketplaceUrl"]);
			Assert.Equal(source.Parameters["marketplaceName"], host.Adapter.Parameters["marketplaceName"]);
			Assert.Contains(host.Adapter.PreInstall, command => command.Arguments.Take(4).SequenceEqual(new[] { "plugin", "marketplace", "add", "$(marketplaceUrl)" }));
		}

		[Fact]
		public void HordeBuildSignsAllUnrealToolboxAssemblies()
		{
			FileInfo? buildGraph = TryFindRepositoryFile("Engine", "Source", "Programs", "Horde", "BuildHorde.xml");
			Assert.NotNull(buildGraph);

			string content = File.ReadAllText(buildGraph!.FullName);

			Assert.Contains("$(ServerToolsStagingDir_UnrealToolbox)/UnrealToolbox*.dll", content, StringComparison.Ordinal);
		}

		static FileInfo FindRepositoryFile(params string[] pathParts)
		{
			FileInfo? file = TryFindRepositoryFile(pathParts);
			Assert.NotNull(file);
			return file;
		}

		static FileInfo? TryFindRepositoryFile(params string[] pathParts)
		{
			DirectoryInfo? directory = new DirectoryInfo(AppContext.BaseDirectory);
			while (directory != null)
			{
				string[] candidateParts = new string[pathParts.Length + 1];
				candidateParts[0] = directory.FullName;
				Array.Copy(pathParts, 0, candidateParts, 1, pathParts.Length);

				string candidate = Path.Combine(candidateParts);
				if (File.Exists(candidate))
				{
					return new FileInfo(candidate);
				}
				directory = directory.Parent;
			}
			return null;
		}
	}
}
