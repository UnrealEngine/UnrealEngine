// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolboxToolMarketplaceTests
	{
		[Fact]
		public async Task InvalidDeploymentEntriesDoNotDisableOtherSettingsOrValidTools()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("ToolOwnedDeploy-");
			try
			{
				FileReference file = new FileReference(Path.Combine(directory.FullName, "Deploy.json"));
				string valid = JsonSerializer.Serialize(ToolOwnedDescriptorFixture.Create(), ToolManifestJson.SerializerOptions);
				string second = JsonSerializer.Serialize(ToolOwnedDescriptorFixture.Create("second-owner"), ToolManifestJson.SerializerOptions);
				FileReference.WriteAllText(file, $$"""
					{
					  "selfUpdate": { "enabled": false, "toolId": "unrelated-settings-loaded" },
					  "hordeMarketplace": { "enabled": true },
					  "toolOwnedTools": [17, { "contractVersion": "bad-type" }, {{valid}}, {{second}}]
					}
					""");
				JsonConfig<DeploySettings> config = new JsonConfig<DeploySettings>(file);
				Assert.True(config.LoadSettings(throwOnError: true));
				Assert.False(config.Current.SelfUpdate.Enabled);
				Assert.Equal("unrelated-settings-loaded", config.Current.SelfUpdate.ToolId);
				Assert.True(config.Current.HordeMarketplace.Enabled);
				RecordingLogger logger = new RecordingLogger();
				ToolboxToolMarketplace source = new ToolboxToolMarketplace(config.Current, logger, () => true);

				IReadOnlyList<MarketplaceTool> tools = await source.GetToolsAsync(CancellationToken.None);

				Assert.Equal(2, tools.Count);
				Assert.Equal(2, logger.Warnings.Count);
				Assert.False(source.LastRefreshWasAuthoritative);
				Assert.All(tools, tool =>
				{
					Assert.Equal(ToolboxToolMarketplace.BuiltInSource, tool.Source);
					Assert.NotNull(tool.ToolOwnedIntegration);
					Assert.Null(tool.LatestDeployment);
					Assert.Null(tool.CurrentDeployment);
					Assert.Null(tool.MsiProductId);
				});
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public async Task CompositionRegistrationNeedsNoRemoteDiscoverySource()
		{
			DeploySettings settings = new DeploySettings
			{
				ToolOwnedTools = ToolOwnedDescriptorFixture.Section(ToolOwnedDescriptorFixture.Create()),
			};
			Assert.False(settings.HordeMarketplace.Enabled);
			Assert.False(settings.GitHubMarketplace.Enabled);
			ServiceCollection services = new ServiceCollection();
			services.AddLogging();
			App.RegisterToolboxToolMarketplace(services, settings);
			await using ServiceProvider provider = services.BuildServiceProvider();
			IToolMarketplace marketplace = Assert.Single(provider.GetServices<IToolMarketplace>());
			Assert.IsType<ToolboxToolMarketplace>(marketplace);
			Assert.Equal(OperatingSystem.IsWindows() ? 1 : 0, (await marketplace.GetToolsAsync(CancellationToken.None)).Count);
		}

		[Fact]
		public void OmittedSectionDoesNotRegisterAnAdditionalMarketplace()
		{
			ServiceCollection services = new ServiceCollection();
			services.AddLogging();
			App.RegisterToolboxToolMarketplace(services, new DeploySettings());
			using ServiceProvider provider = services.BuildServiceProvider();
			Assert.Empty(provider.GetServices<IToolMarketplace>());
		}

		[Fact]
		public async Task OmittedSectionAndNonWindowsPlatformExposeNoToolOwnedEntries()
		{
			DeploySettings settings = new DeploySettings();
			ToolboxToolMarketplace source = CreateSource(settings);
			Assert.False(source.IsConfigured);
			Assert.Empty(await source.GetToolsAsync(CancellationToken.None));
			settings.ToolOwnedTools = ToolOwnedDescriptorFixture.Section(ToolOwnedDescriptorFixture.Create());
			ToolboxToolMarketplace nonWindows = new ToolboxToolMarketplace(settings, NullLogger<ToolboxToolMarketplace>.Instance, () => false);
			Assert.Empty(await nonWindows.GetToolsAsync(CancellationToken.None));
			Assert.True(nonWindows.LastRefreshWasAuthoritative);
		}

		[Theory]
		[InlineData("owner")]
		[InlineData("version")]
		[InlineData("type")]
		[InlineData("section")]
		[InlineData("duplicate")]
		public async Task InvalidRefreshRetainsTrustedDescriptorAndAcceptsOtherValidEntries(string fault)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			DeploySettings settings = new DeploySettings { ToolOwnedTools = ToolOwnedDescriptorFixture.Section(descriptor) };
			ToolboxToolMarketplace source = CreateSource(settings);
			MarketplaceTool original = Assert.Single(await source.GetToolsAsync(CancellationToken.None));
			descriptor.Revision = "untrusted-replacement";
			descriptor.Name = "Must not replace trusted metadata";
			ToolOwnedToolDescriptor other = ToolOwnedDescriptorFixture.Create("valid-other", "integration-2");
			switch (fault)
			{
				case "owner": descriptor.LifecycleOwner = "unknown"; break;
				case "version": descriptor.ContractVersion = 2; break;
			}
			settings.ToolOwnedTools = fault switch
			{
				"type" => JsonSerializer.SerializeToElement(new object[] { new { id = descriptor.Id, runCommand = 123 }, other }, ToolManifestJson.SerializerOptions),
				"section" => JsonSerializer.SerializeToElement(new { notAnArray = true }),
				"duplicate" => ToolOwnedDescriptorFixture.Section(descriptor, descriptor, other),
				_ => ToolOwnedDescriptorFixture.Section(descriptor, other),
			};

			IReadOnlyList<MarketplaceTool> refreshed = await source.GetToolsAsync(CancellationToken.None);

			Assert.Same(original, Assert.Single(refreshed, tool => tool.Id == original.Id));
			Assert.Equal("integration-1", original.ToolOwnedIntegration?.Revision);
			Assert.False(source.LastRefreshWasAuthoritative);
			if (fault != "section")
			{
				Assert.Contains(refreshed, tool => tool.Id == new ToolId("valid-other"));
			}
		}

		[Fact]
		public async Task DescriptorRevisionChangesMetadataWithoutApplicationVersionOrDeployment()
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create(revision: "9000");
			DeploySettings settings = new DeploySettings { ToolOwnedTools = ToolOwnedDescriptorFixture.Section(descriptor) };
			ToolboxToolMarketplace source = CreateSource(settings);
			Assert.Equal("9000", Assert.Single(await source.GetToolsAsync(CancellationToken.None)).ToolOwnedIntegration?.Revision);
			descriptor.Revision = "1";
			settings.ToolOwnedTools = ToolOwnedDescriptorFixture.Section(descriptor);

			MarketplaceTool tool = Assert.Single(await source.GetToolsAsync(CancellationToken.None));

			Assert.Equal("1", tool.ToolOwnedIntegration?.Revision);
			Assert.Null(tool.LatestDeployment);
			Assert.Null(tool.CurrentDeployment);
			Assert.True(source.LastRefreshWasAuthoritative);
		}

		[Fact]
		public void ValidatedMetadataCannotBeMutatedThroughInputOrReturnedDescriptor()
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			ToolOwnedIntegration integration = new ToolOwnedIntegration(descriptor, ToolboxToolMarketplace.BuiltInSource);
			descriptor.Revision = "changed-input";
			descriptor.ExternalInstallation!.ExecutablePath = @"C:\Changed\Tool.exe";
			ToolOwnedToolDescriptor copy = integration.ReadDescriptor();
			Assert.Equal("integration-1", copy.Revision);
			Assert.Equal(@"%LOCALAPPDATA%\ToolOwnedFixture\Tool.exe", copy.ExternalInstallation?.ExecutablePath);
			copy.RunCommand!.FileName = @"C:\ChangedAgain\Tool.exe";
			Assert.Equal(@"%LOCALAPPDATA%\ToolOwnedFixture\Tool.exe", integration.ReadDescriptor().RunCommand?.FileName);
		}

		[Theory]
		[InlineData("icon")]
		[InlineData("command-asset")]
		public async Task ShippedSourceRejectsPackageAssets(string asset)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			if (asset == "icon")
			{
				descriptor.Icon = "assets/tool.png";
			}
			else
			{
				descriptor.ExternalInstallation!.SetupUrl = null;
				descriptor.InstallCommand = new ToolCommand { FileName = @"bootstrap\setup.exe" };
			}
			ToolboxToolMarketplace source = CreateSource(new DeploySettings { ToolOwnedTools = ToolOwnedDescriptorFixture.Section(descriptor) });
			Assert.Empty(await source.GetToolsAsync(CancellationToken.None));
			Assert.False(source.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task CanceledRefreshLeavesLastTrustedSnapshotIntact()
		{
			DeploySettings settings = new DeploySettings { ToolOwnedTools = ToolOwnedDescriptorFixture.Section(ToolOwnedDescriptorFixture.Create()) };
			ToolboxToolMarketplace source = CreateSource(settings);
			MarketplaceTool trusted = Assert.Single(await source.GetToolsAsync(CancellationToken.None));
			settings.ToolOwnedTools = ToolOwnedDescriptorFixture.Section(ToolOwnedDescriptorFixture.Create(revision: "replacement"));
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => source.GetToolsAsync(cancellation.Token));
			settings.ToolOwnedTools = JsonSerializer.SerializeToElement(123);
			Assert.Same(trusted, Assert.Single(await source.GetToolsAsync(CancellationToken.None)));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task CancellationDuringParsingDoesNotPublishPartialRefresh(bool finalEntry)
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			RecordingLogger logger = new RecordingLogger { OnWarning = () => cancellation.Cancel() };
			DeploySettings settings = new DeploySettings { ToolOwnedTools = ToolOwnedDescriptorFixture.Section(ToolOwnedDescriptorFixture.Create()) };
			ToolboxToolMarketplace source = new ToolboxToolMarketplace(settings, logger, () => true);
			MarketplaceTool trusted = Assert.Single(await source.GetToolsAsync(CancellationToken.None));
			ToolOwnedToolDescriptor replacement = ToolOwnedDescriptorFixture.Create(revision: "replacement");
			ToolOwnedToolDescriptor invalid = ToolOwnedDescriptorFixture.Create("invalid");
			invalid.ContractVersion = 2;
			ToolOwnedToolDescriptor later = ToolOwnedDescriptorFixture.Create("later");
			settings.ToolOwnedTools = finalEntry
				? ToolOwnedDescriptorFixture.Section(replacement, invalid)
				: ToolOwnedDescriptorFixture.Section(replacement, invalid, later);

			// The logger cancels after one valid entry and one rejected entry have been parsed.
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => source.GetToolsAsync(cancellation.Token));

			Assert.True(cancellation.IsCancellationRequested);
			Assert.Single(logger.Warnings);
			Assert.True(source.LastRefreshWasAuthoritative);
			settings.ToolOwnedTools = JsonSerializer.SerializeToElement(123);
			Assert.Same(trusted, Assert.Single(await source.GetToolsAsync(CancellationToken.None)));
			Assert.Equal("integration-1", trusted.ToolOwnedIntegration?.Revision);

			settings.ToolOwnedTools = ToolOwnedDescriptorFixture.Section(replacement, later);
			IReadOnlyList<MarketplaceTool> refreshed = await source.GetToolsAsync(CancellationToken.None);
			Assert.Equal(2, refreshed.Count);
			Assert.Equal("replacement", Assert.Single(refreshed, tool => tool.Id == trusted.Id).ToolOwnedIntegration?.Revision);
			Assert.True(source.LastRefreshWasAuthoritative);
		}

		[Theory]
		[InlineData("empty")]
		[InlineData("missing")]
		[InlineData("non-windows")]
		[InlineData("invalid")]
		public async Task CancellationBeforeEarlyReturnPreservesTrustedRefresh(string section)
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			bool cancelOnPlatformCheck = false;
			RecordingLogger logger = new RecordingLogger { OnWarning = () => cancellation.Cancel() };
			DeploySettings settings = new DeploySettings { ToolOwnedTools = ToolOwnedDescriptorFixture.Section(ToolOwnedDescriptorFixture.Create()) };
			ToolboxToolMarketplace source = new ToolboxToolMarketplace(settings, logger, () =>
			{
				if (cancelOnPlatformCheck)
				{
					cancellation.Cancel();
				}
				return !cancelOnPlatformCheck || section != "non-windows";
			});
			MarketplaceTool trusted = Assert.Single(await source.GetToolsAsync(CancellationToken.None));
			settings.ToolOwnedTools = section switch
			{
				"empty" => ToolOwnedDescriptorFixture.Section(),
				"missing" => null,
				"invalid" => JsonSerializer.SerializeToElement(123),
				_ => settings.ToolOwnedTools,
			};
			cancelOnPlatformCheck = section != "invalid";

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => source.GetToolsAsync(cancellation.Token));
			Assert.True(source.LastRefreshWasAuthoritative);
			cancelOnPlatformCheck = false;
			settings.ToolOwnedTools = JsonSerializer.SerializeToElement(123);
			Assert.Same(trusted, Assert.Single(await source.GetToolsAsync(CancellationToken.None)));
			Assert.False(source.LastRefreshWasAuthoritative);
		}

		static ToolboxToolMarketplace CreateSource(DeploySettings settings)
			=> new ToolboxToolMarketplace(settings, NullLogger<ToolboxToolMarketplace>.Instance, () => true);

		sealed class RecordingLogger : ILogger<ToolboxToolMarketplace>
		{
			public List<string> Warnings { get; } = new List<string>();
			public Action? OnWarning { get; init; }
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel == LogLevel.Warning)
				{
					Warnings.Add(formatter(state, exception));
					OnWarning?.Invoke();
				}
			}
		}
	}
}
