// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Authentication;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection("Sentry")]
	public class ToolCatalogRefreshTests : IDisposable
	{
		readonly SynchronizationContext? _previousContext = SynchronizationContext.Current;
		readonly DirectoryReference _root = new DirectoryReference(Path.Combine(TestDirectories.GetTempPath(), "UnrealToolbox.Tests", nameof(ToolCatalogRefreshTests), Guid.NewGuid().ToString("N")));

		public ToolCatalogRefreshTests()
		{
			SynchronizationContext.SetSynchronizationContext(null);
		}

		public void Dispose()
		{
			SynchronizationContext.SetSynchronizationContext(_previousContext);
			if (DirectoryReference.Exists(_root))
			{
				Directory.Delete(_root.FullName, recursive: true);
			}
		}

		ToolCatalog CreateCatalog(params IToolMarketplace[] marketplaces)
			=> CreateCatalog(null, marketplaces);

		ToolCatalog CreateCatalog(ToolboxSentry? sentry, params IToolMarketplace[] marketplaces)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("manual-refresh-test");
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"),
				NullToolLaunchSettingsService.Instance, null, null,
				FileReference.Combine(_root, "Tools.json"), DirectoryReference.Combine(_root, "Tools"), sentry: sentry);
		}

		sealed class TestMarketplace : IToolMarketplace, IToolMarketplaceRefreshState
		{
			int _pollCount;
			public bool IsConfigured { get; set; } = true;
			public bool LastRefreshWasAuthoritative { get; set; } = true;
			public int PollCount => Volatile.Read(ref _pollCount);
			public Func<int, CancellationToken, Task<IReadOnlyList<MarketplaceTool>>> Poll { get; set; } = (_, _) => Task.FromResult<IReadOnlyList<MarketplaceTool>>(Array.Empty<MarketplaceTool>());
			public event Action? OnStateChanged { add { } remove { } }

			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
				=> Poll(Interlocked.Increment(ref _pollCount), cancellationToken);
		}

		sealed class RecoveryMarketplace : IToolMarketplace, IToolMarketplaceSource, IToolMarketplaceRefreshState
		{
			public ToolSourceInfo Source { get; set; } = new ToolSourceInfo(ToolSourceKind.External, "Recovery test");
			public bool IsConfigured => true;
			public bool LastRefreshWasAuthoritative { get; set; } = true;
			public IReadOnlyList<ToolMarketplaceException> LastRefreshPartialFailures { get; set; } = Array.Empty<ToolMarketplaceException>();
			public Exception? Error { get; set; }
			public IReadOnlyList<MarketplaceTool> Tools { get; set; } = Array.Empty<MarketplaceTool>();
			public event Action? OnStateChanged { add { } remove { } }
			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
				=> Error == null ? Task.FromResult(Tools) : Task.FromException<IReadOnlyList<MarketplaceTool>>(Error);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task HandoffShowsOnlySafeErrorsFromItsOwnSourceAndClearsThemAfterRefresh(bool safeError)
		{
			const string recoveryMessage = "Verification needs recovery. Contact Toolbox support with the logs.";
			RecoveryMarketplace marketplace = new RecoveryMarketplace
			{
				Error = safeError ? new ToolMarketplaceException(recoveryMessage) : new IOException("private diagnostic"),
			};
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000002"));
			MarketplaceToolDeployment cached = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				IsCached = true,
				ExtractAsync = (_, _) => throw new InvalidOperationException("Catalog status must not download a package."),
			};
			MarketplaceTool tool = new MarketplaceTool(new ToolId("recovery-test"), "Recovery test", "", null, cached, marketplace.Source);
			MarketplaceTool other = new MarketplaceTool(new ToolId("other-source"), "Other source", "", null, cached, new ToolSourceInfo(ToolSourceKind.Horde, "Other"));
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.AutoUpdate = false;
			catalog.SetMarketplaceTools(new[] { tool, other });
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Equal(safeError ? recoveryMessage : null, ((IToolCatalog)catalog).RefreshError);
			ToolUpdateResponse blocked = catalog.HandleToolUpdate(new ToolUpdateRequest("status", "recovery-test"));
			Assert.False(blocked.CanInstall);
			Assert.Equal(safeError, blocked.InstallBlockReason == recoveryMessage);
			Assert.DoesNotContain("private diagnostic", blocked.InstallBlockReason ?? "", StringComparison.Ordinal);
			ToolUpdateResponse unrelated = catalog.HandleToolUpdate(new ToolUpdateRequest("status", "other-source"));
			Assert.NotEqual(recoveryMessage, unrelated.InstallBlockReason);

			marketplace.Error = null;
			marketplace.Tools = new[] { tool };
			await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Null(((IToolCatalog)catalog).RefreshError);
			ToolUpdateResponse stillCached = catalog.HandleToolUpdate(new ToolUpdateRequest("status", "recovery-test"));
			Assert.False(stillCached.CanInstall);
			Assert.NotEqual(recoveryMessage, stillCached.InstallBlockReason);

			marketplace.Tools = new[] { new MarketplaceTool(tool.Id, tool.Name, tool.Description, null, cached with { IsCached = false }, marketplace.Source) };
			await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			ToolUpdateResponse ready = catalog.HandleToolUpdate(new ToolUpdateRequest("status", "recovery-test"));
			Assert.True(ready.CanInstall);
			Assert.Null(ready.InstallBlockReason);
		}

		[Fact]
		public async Task PartialSourceFailureShowsSupportMessageWithoutPruning()
		{
			const string recoveryMessage = "Verification for coordinator needs recovery. Contact Toolbox support with the logs.";
			using SentryTestScope sentry = new SentryTestScope();
			RecoveryMarketplace marketplace = new RecoveryMarketplace();
			MarketplaceToolDeployment live = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000003")), "1.0")
			{
				ExtractAsync = (_, _) => throw new InvalidOperationException("A catalog refresh must not download a package."),
			};
			MarketplaceTool launchIt = new MarketplaceTool(new ToolId("launchit"), "LaunchIt", "", null, live, marketplace.Source);
			MarketplaceTool coordinator = new MarketplaceTool(new ToolId("coordinator"), "Coordinator", "", null, live, marketplace.Source);
			MarketplaceTool unrelated = coordinator with { Id = new ToolId("unrelated"), LatestDeployment = live with { IsCached = true } };
			marketplace.Tools = new[] { launchIt, coordinator, unrelated };
			await using ToolCatalog catalog = CreateCatalog(sentry.Sentry, marketplace);
			catalog.AutoUpdate = false;
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));

			marketplace.Tools = new[] { launchIt };
			marketplace.LastRefreshWasAuthoritative = false;
			marketplace.LastRefreshPartialFailures = new[] { new ToolMarketplaceException(recoveryMessage, coordinator.Id) };
			Assert.Equal(ToolCatalogRefreshResult.Failed,
				await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));

			Assert.Equal(recoveryMessage, ((IToolCatalog)catalog).RefreshError);
			IToolCatalogItem blocked = Assert.Single(((IToolCatalog)catalog).Items, item => item.Id == coordinator.Id);
			Assert.Equal(recoveryMessage, blocked.MarketplaceRefreshError);
			Assert.False(blocked.IsInstallReady);
			Assert.True(Assert.Single(((IToolCatalog)catalog).Items, item => item.Id == launchIt.Id).IsInstallReady);
			Assert.Null(Assert.Single(((IToolCatalog)catalog).Items, item => item.Id == unrelated.Id).MarketplaceRefreshError);
			Assert.DoesNotContain(recoveryMessage, File.ReadAllText(FileReference.Combine(_root, "Tools.json").FullName), StringComparison.Ordinal);

			marketplace.Tools = new[] { launchIt, coordinator, unrelated };
			marketplace.LastRefreshWasAuthoritative = true;
			marketplace.LastRefreshPartialFailures = Array.Empty<ToolMarketplaceException>();
			Assert.Equal(ToolCatalogRefreshResult.Success,
				await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Null(blocked.MarketplaceRefreshError);
			Assert.True(blocked.IsInstallReady);
			await catalog.StopAsync(CancellationToken.None);
			await sentry.FlushAsync();
			Assert.Single(sentry.Transport.Events);
		}

		[Fact]
		public async Task ApplicationUpdateCannotUseARetainedDeploymentUntilVerificationRecovers()
		{
			const string recoveryMessage = "Verification needs recovery.";
			ToolId toolId = new ToolId("application-update-recovery");
			ToolDeploymentId currentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
			RecoveryMarketplace marketplace = new RecoveryMarketplace { Source = new ToolSourceInfo(ToolSourceKind.Horde, "Update repair test") };
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0")
			{
				ExtractAsync = (_, _) => throw new InvalidOperationException("An unavailable update must not download a package."),
			};
			MarketplaceTool tool = new MarketplaceTool(toolId, "Update repair test", "", null, latest, marketplace.Source);
			marketplace.Tools = new[] { tool };
			DirectoryReference currentDir = ManagedToolStorage.GetDeploymentDirectory(Path.Combine(_root.FullName, "Tools"), toolId, currentId);
			DirectoryReference.CreateDirectory(currentDir);
			FileReference.WriteAllText(FileReference.Combine(currentDir, "Toolbox.json"), "{}");
			FileReference.WriteAllText(FileReference.Combine(_root, "Tools.json"), JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[] { new { id = toolId.ToString(), name = tool.Name, description = "", current = new { id = currentId.ToString(), version = "1.0" },
					sourceKind = ToolSourceKind.Horde, sourceDetail = "Update repair test" } },
			}));
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(ToolCatalogRefreshResult.Success,
				await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.True(catalog.HandleToolUpdate(new ToolUpdateRequest("status", toolId.ToString())).UpdateAvailable);

			marketplace.Tools = Array.Empty<MarketplaceTool>();
			marketplace.LastRefreshWasAuthoritative = false;
			marketplace.LastRefreshPartialFailures = new[] { new ToolMarketplaceException(recoveryMessage, toolId) };
			Assert.Equal(ToolCatalogRefreshResult.Failed,
				await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(currentId, item.Current?.Id);
			Assert.Equal(latest.Id, item.Latest?.Id);
			Assert.Equal(recoveryMessage, item.MarketplaceRefreshError);
			ToolUpdateResponse blocked = catalog.HandleToolUpdate(new ToolUpdateRequest("status", toolId.ToString()));
			Assert.False(blocked.Ok);
			Assert.Equal("unavailable", blocked.State);
			Assert.Equal(recoveryMessage, blocked.Message);
			Assert.Equal(recoveryMessage, blocked.InstallBlockReason);
			Assert.False(blocked.UpdateAvailable);
			ToolUpdateResponse rejected = catalog.HandleToolUpdate(new ToolUpdateRequest("update", toolId.ToString(), latest.Id.ToString(), new[] { 1234 }),
				_ => throw new InvalidOperationException("Verification must be checked before capturing application processes."));
			Assert.False(rejected.Ok);
			Assert.Equal("unavailable", rejected.State);
			Assert.Null(item.Pending);

			marketplace.Tools = new[] { tool };
			marketplace.LastRefreshWasAuthoritative = true;
			marketplace.LastRefreshPartialFailures = Array.Empty<ToolMarketplaceException>();
			Assert.Equal(ToolCatalogRefreshResult.Success,
				await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Null(item.MarketplaceRefreshError);
			Assert.True(catalog.HandleToolUpdate(new ToolUpdateRequest("status", toolId.ToString())).UpdateAvailable);
		}

		[Fact]
		public async Task PerToolRefreshErrorCannotAffectAnotherSourceWithTheSameId()
		{
			RecoveryMarketplace marketplace = new RecoveryMarketplace
			{
				LastRefreshWasAuthoritative = false,
				LastRefreshPartialFailures = new[] { new ToolMarketplaceException("Other source needs recovery.", new ToolId("same-id")) },
			};
			MarketplaceToolDeployment live = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000003")), "1.0")
			{
				ExtractAsync = (_, _) => throw new InvalidOperationException("A refresh must not download a package."),
			};
			MarketplaceTool tool = new MarketplaceTool(new ToolId("same-id"), "Other tool", "", null, live, new ToolSourceInfo(ToolSourceKind.Horde, "Other"));
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.AutoUpdate = false;
			catalog.SetMarketplaceTools(new[] { tool });
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.MarketplaceRefreshError);
			Assert.True(item.IsInstallReady);
		}

		[Fact]
		public async Task AuthoritativeRemovalClearsVerificationErrorWhenAnotherSourceOffersTheInstalledId()
		{
			ToolId toolId = new ToolId("same-id");
			RecoveryMarketplace owner = new RecoveryMarketplace { LastRefreshWasAuthoritative = false,
				LastRefreshPartialFailures = new[] { new ToolMarketplaceException("Owner verification failed.", toolId) } };
			TestMarketplace other = new TestMarketplace();
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(ToolDeploymentId.Parse("000000000000000000000001"), "1.0", null, new ToolConfig());
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(ToolDeploymentId.Parse("000000000000000000000002"), "2.0")
			{
				ExtractAsync = (_, _) => throw new InvalidOperationException("A refresh must not download a package."),
			};
			MarketplaceTool tool = new MarketplaceTool(toolId, "Installed owner tool", "", null, latest, owner.Source, current);
			await using ToolCatalog catalog = CreateCatalog(owner, other);
			catalog.AutoUpdate = false;
			catalog.SetMarketplaceTools(new[] { tool });
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal("Owner verification failed.", item.MarketplaceRefreshError);

			owner.LastRefreshPartialFailures = Array.Empty<ToolMarketplaceException>();
			owner.LastRefreshWasAuthoritative = true;
			other.Poll = (_, _) => Task.FromResult<IReadOnlyList<MarketplaceTool>>(new[] { tool with { Source = new ToolSourceInfo(ToolSourceKind.Horde, "Other"), CurrentDeployment = null } });
			await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();

			Assert.Equal(owner.Source, item.Source);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Null(item.Latest);
			Assert.Null(item.MarketplaceRefreshError);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task AuthoritativeUgsRemovalDiscoversTheSelectedAlternateOfferInTheSameRefresh(bool authoritative)
		{
			ToolId toolId = new ToolId("same-id");
			RecoveryMarketplace owner = new RecoveryMarketplace
			{
				Source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync"),
			};
			TestMarketplace alternate = new TestMarketplace();
			CurrentToolDeploymentInfo installed = new CurrentToolDeploymentInfo(ToolDeploymentId.Parse("000000000000000000000001"), "1.0", null, new ToolConfig());
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(ToolDeploymentId.Parse("000000000000000000000002"), "2.0")
			{
				ExtractAsync = (_, _) => throw new InvalidOperationException("A catalog refresh must not download a package."),
			};
			MarketplaceTool ownerTool = new MarketplaceTool(toolId, "UGS owner", "", null, latest, owner.Source, installed);
			owner.Tools = new[] { ownerTool };
			await using ToolCatalog catalog = CreateCatalog(owner, alternate);
			catalog.AutoUpdate = false;
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(installed.Id, Assert.Single(((IToolCatalog)catalog).Items).Current?.Id);
			catalog.SetPinned(toolId, true);
			catalog.UpdateMainThread();
			int pinOrder = Assert.Single(((IToolCatalog)catalog).Items).PinOrder;
			Assert.True(pinOrder > 0);

			ToolSourceInfo alternateSource = new ToolSourceInfo(ToolSourceKind.Horde, "Alternate");
			owner.Tools = Array.Empty<MarketplaceTool>();
			owner.LastRefreshWasAuthoritative = authoritative;
			alternate.Poll = (_, _) => Task.FromResult<IReadOnlyList<MarketplaceTool>>(new[] { ownerTool with
			{
				Name = "Alternate offer",
				Source = alternateSource,
				CurrentDeployment = null,
			} });
			await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(authoritative ? alternateSource : owner.Source, item.Source);
			if (authoritative)
			{
				Assert.Null(item.Current);
			}
			else
			{
				Assert.Equal(installed.Id, item.Current?.Id);
			}
			Assert.Equal(latest.Id, item.Latest?.Id);
			Assert.Equal(authoritative ? "Alternate offer" : ownerTool.Name, item.Name);
			Assert.True(item.IsPinned);
			Assert.Equal(pinOrder, item.PinOrder);
			await catalog.DisposeAsync();
			using JsonDocument saved = JsonDocument.Parse(File.ReadAllText(FileReference.Combine(_root, "Tools.json").FullName));
			JsonElement savedItem = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray());
			Assert.True(savedItem.GetProperty("isPinned").GetBoolean());
			Assert.Equal(pinOrder, savedItem.GetProperty("pinOrder").GetInt32());
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task VerificationFailureClearsWhenACachedOfferChangesSource(bool hasCachedDeployment)
		{
			ToolId toolId = new ToolId("same-id");
			RecoveryMarketplace original = new RecoveryMarketplace { LastRefreshWasAuthoritative = false,
				LastRefreshPartialFailures = new[] { new ToolMarketplaceException("Original source needs recovery.", toolId) } };
			TestMarketplace replacement = new TestMarketplace();
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(ToolDeploymentId.Parse("000000000000000000000002"), "2.0")
			{
				ExtractAsync = (_, _) => throw new InvalidOperationException("A catalog refresh must not download a package."),
			};
			MarketplaceTool tool = new MarketplaceTool(toolId, "Original tool", "", null, latest, original.Source);
			await using ToolCatalog catalog = CreateCatalog(original, replacement);
			catalog.AutoUpdate = false;
			catalog.SetMarketplaceTools(new[] { tool });
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal("Original source needs recovery.", item.MarketplaceRefreshError);

			ToolSourceInfo replacementSource = new ToolSourceInfo(ToolSourceKind.Horde, "Replacement");
			replacement.Poll = (_, _) => Task.FromResult<IReadOnlyList<MarketplaceTool>>(new[] { tool with
			{
				Source = replacementSource,
				LatestDeployment = hasCachedDeployment ? latest with { IsCached = true } : null,
			} });
			await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();

			Assert.Equal(replacementSource, item.Source);
			Assert.Null(item.MarketplaceRefreshError);
			Assert.False(item.IsInstallReady);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task LegacyVerificationFailureRequiresOneMatchingSource(bool ambiguous)
		{
			const string message = "Verification needs recovery. Contact Toolbox support with the logs.";
			ToolId toolId = new ToolId("legacy-tool");
			DirectoryReference.CreateDirectory(_root);
			FileReference.WriteAllText(FileReference.Combine(_root, "Tools.json"), JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[] { new { id = toolId.ToString(), name = "Legacy tool", description = "", sourceKind = ToolSourceKind.External, sourceDetail = "", isPinned = true } },
			}));
			RecoveryMarketplace first = new RecoveryMarketplace { LastRefreshWasAuthoritative = false,
				LastRefreshPartialFailures = new[] { new ToolMarketplaceException(message, toolId) } };
			RecoveryMarketplace second = new RecoveryMarketplace { Source = new ToolSourceInfo(ToolSourceKind.External, "Another source"), LastRefreshWasAuthoritative = false,
				LastRefreshPartialFailures = ambiguous ? new[] { new ToolMarketplaceException("Another source failed.", toolId) } : Array.Empty<ToolMarketplaceException>() };
			await using ToolCatalog catalog = CreateCatalog(first, second);
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(ambiguous ? null : message, item.MarketplaceRefreshError);
			Assert.Equal(new ToolSourceInfo(ToolSourceKind.External, String.Empty), item.Source);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task PerToolRefreshErrorRequiresFreshMetadataToClear(bool sourceThrows)
		{
			const string recoveryMessage = "Verification needs recovery. Contact Toolbox support with the logs.";
			RecoveryMarketplace marketplace = new RecoveryMarketplace { LastRefreshWasAuthoritative = false };
			MarketplaceToolDeployment live = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000003")), "1.0")
			{
				ExtractAsync = (_, _) => throw new InvalidOperationException("A refresh must not download a package."),
			};
			MarketplaceTool tool = new MarketplaceTool(new ToolId("recovery-test"), "Recovery test", "", null, live, marketplace.Source);
			marketplace.LastRefreshPartialFailures = new[] { new ToolMarketplaceException(recoveryMessage, tool.Id) };
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.AutoUpdate = false;
			catalog.SetMarketplaceTools(new[] { tool });
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(recoveryMessage, item.MarketplaceRefreshError);

			marketplace.LastRefreshPartialFailures = Array.Empty<ToolMarketplaceException>();
			marketplace.Error = sourceThrows ? new IOException("Source unavailable.") : null;
			marketplace.Tools = new[] { tool with { LatestDeployment = live with { IsCached = true } } };
			await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(recoveryMessage, item.MarketplaceRefreshError);
			Assert.False(item.IsInstallReady);

			marketplace.Error = null;
			marketplace.Tools = new[] { tool };
			marketplace.LastRefreshWasAuthoritative = true;
			await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Null(item.MarketplaceRefreshError);
			Assert.True(item.IsInstallReady);
		}

		[Fact]
		public async Task RepeatedSourceFailureIsCapturedOnceUntilCleanRefresh()
		{
			// A stuck source fails on every poll. One event per failure keeps the issue readable, and a clean refresh re-arms it so a later return is reported.
			const string recoveryMessage = "Verification for coordinator needs recovery. Contact Toolbox support with the logs.";
			using SentryTestScope sentry = new SentryTestScope();
			RecoveryMarketplace marketplace = new RecoveryMarketplace { Error = new ToolMarketplaceException(recoveryMessage) };
			await using ToolCatalog catalog = CreateCatalog(sentry.Sentry, marketplace);
			catalog.AutoUpdate = false;
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
			marketplace.Error = new ToolMarketplaceException(recoveryMessage);
			await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			await sentry.FlushAsync();
			Assert.Single(sentry.Transport.Events);

			marketplace.Error = null;
			Assert.Equal(ToolCatalogRefreshResult.Success,
				await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));

			marketplace.LastRefreshWasAuthoritative = false;
			for (int poll = 0; poll < 2; poll++)
			{
				marketplace.LastRefreshPartialFailures = new[] { new ToolMarketplaceException(recoveryMessage) };
				await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			}
			await catalog.StopAsync(CancellationToken.None);
			await sentry.FlushAsync();
			Assert.Equal(2, sentry.Transport.Events.Count);
		}

		static TaskCompletionSource<IReadOnlyList<MarketplaceTool>> NewPoll()
			=> new TaskCompletionSource<IReadOnlyList<MarketplaceTool>>(TaskCreationOptions.RunContinuationsAsynchronously);

		[Fact]
		public async Task ManualRefreshFindsNewVersionWithoutInstallingWhenAutoUpdateIsOff()
		{
			ToolId toolId = new ToolId("manual-refresh");
			ToolDeploymentId oldId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
			ToolDeploymentId newId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000002"));
			int extractionCount = 0;
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(oldId, "1.0", null, new ToolConfig());
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(newId, "2.0")
			{
				ExtractAsync = (_, _) => { Interlocked.Increment(ref extractionCount); return Task.CompletedTask; },
			};
			TestMarketplace marketplace = new TestMarketplace
			{
				Poll = (count, _) => Task.FromResult<IReadOnlyList<MarketplaceTool>>(new[]
				{
					new MarketplaceTool(toolId, "Manual refresh", "", null, count == 1 ? new MarketplaceToolDeployment(oldId, "1.0") { ExtractAsync = (_, _) => Task.CompletedTask } : latest,
						new ToolSourceInfo(ToolSourceKind.Horde, "test"), current),
				}),
			};
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.AutoUpdate = false;
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));

			ToolCatalogRefreshResult result = await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));

			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(ToolCatalogRefreshResult.Success, result);
			Assert.Equal(2, marketplace.PollCount);
			Assert.Equal(newId, item.Latest?.Id);
			Assert.Equal(oldId, item.Current?.Id);
			Assert.Null(item.Pending);
			Assert.Equal(0, Volatile.Read(ref extractionCount));
			Assert.False(catalog.AutoUpdate);
		}

		[Fact]
		public async Task ManualRefreshReportsAuthenticationEvenWhenAnotherSourceFailsFirst()
		{
			TestMarketplace unavailable = new TestMarketplace
			{
				Poll = (_, _) => throw new HttpRequestException("Unavailable", null, HttpStatusCode.ServiceUnavailable),
			};
			TestMarketplace unauthenticated = new TestMarketplace
			{
				Poll = (_, _) => throw new InvalidCredentialException("No access token available."),
			};
			await using ToolCatalog catalog = CreateCatalog(unavailable, unauthenticated);
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Equal(ToolCatalogRefreshResult.AuthenticationRequired,
				await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
		}

		[Fact]
		public async Task CachedOrPartialSourceResultsDoNotReportSuccessfulManualRefresh()
		{
			using SentryTestScope sentry = new SentryTestScope();
			TestMarketplace marketplace = new TestMarketplace { LastRefreshWasAuthoritative = false };
			await using ToolCatalog catalog = CreateCatalog(sentry.Sentry, marketplace);
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Equal(ToolCatalogRefreshResult.Failed,
				await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			await catalog.StopAsync(CancellationToken.None);
			await sentry.FlushAsync();
			Assert.Equal(2, sentry.Transport.Transactions.Count);
			Assert.All(sentry.Transport.Transactions, transaction =>
			{
				Assert.Equal("internal_error", transaction.GetProperty("contexts").GetProperty("trace").GetProperty("status").GetString());
				JsonElement marketplaceSpan = Assert.Single(transaction.GetProperty("spans").EnumerateArray().Where(span => span.GetProperty("op").GetString() == "marketplace.refresh"));
				Assert.Equal("internal_error", marketplaceSpan.GetProperty("status").GetString());
			});
			Assert.Empty(sentry.Transport.Events);
		}

		[Fact]
		public async Task StartupRefreshFinishesParallelChildrenBeforeReadinessAndLaterRefreshStartsNewTrace()
		{
			using SentryTestScope sentry = new SentryTestScope();
			TaskCompletionSource bothStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int started = 0;
			async Task<IReadOnlyList<MarketplaceTool>> PollAsync(int count, CancellationToken cancellationToken)
			{
				if (Interlocked.Increment(ref started) >= 2)
				{
					bothStarted.TrySetResult();
				}
				await bothStarted.Task.WaitAsync(cancellationToken);
				return Array.Empty<MarketplaceTool>();
			}
			TestMarketplace first = new TestMarketplace { Poll = PollAsync };
			TestMarketplace second = new TestMarketplace { Poll = PollAsync };
			await using ToolCatalog catalog = CreateCatalog(sentry.Sentry, first, second);
			using (ToolboxSentry.Operation? startup = sentry.Sentry.StartOperation("app.startup"))
			{
				catalog.StartupTraceParent = startup;
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
				startup?.SetOutcome("success");
			}
			await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			await catalog.StopAsync(CancellationToken.None);
			await sentry.FlushAsync();
			Assert.Equal(2, sentry.Transport.Transactions.Count);
			JsonElement startupTrace = Assert.Single(sentry.Transport.Transactions.Where(transaction => transaction.GetProperty("transaction").GetString() == "app.startup"));
			JsonElement refreshSpan = Assert.Single(startupTrace.GetProperty("spans").EnumerateArray().Where(span => span.GetProperty("op").GetString() == "catalog.refresh"));
			Assert.Equal("ok", refreshSpan.GetProperty("status").GetString());
			Assert.True(refreshSpan.GetProperty("timestamp").GetDateTimeOffset() <= startupTrace.GetProperty("timestamp").GetDateTimeOffset());
			JsonElement[] marketplaceSpans = startupTrace.GetProperty("spans").EnumerateArray().Where(span => span.GetProperty("op").GetString() == "marketplace.refresh").ToArray();
			Assert.Equal(2, marketplaceSpans.Length);
			Assert.All(marketplaceSpans, span => Assert.Equal(refreshSpan.GetProperty("span_id").GetString(), span.GetProperty("parent_span_id").GetString()));
			Assert.Single(sentry.Transport.Transactions.Where(transaction => transaction.GetProperty("transaction").GetString() == "catalog.refresh"));
			Assert.Empty(sentry.Transport.Events);
		}

		[Fact]
		public async Task NoConfiguredSourcesDoNotReportSuccessfulManualRefresh()
		{
			TestMarketplace marketplace = new TestMarketplace { IsConfigured = false };
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Equal(ToolCatalogRefreshResult.Unavailable,
				await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Equal(0, marketplace.PollCount);
		}

		[Fact]
		public async Task ManualRequestDuringOlderPollWaitsForFreshPollEvenIfOlderSourceIgnoresCancellation()
		{
			TaskCompletionSource firstStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource secondStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<IReadOnlyList<MarketplaceTool>> first = NewPoll();
			TaskCompletionSource<IReadOnlyList<MarketplaceTool>> second = NewPoll();
			TestMarketplace marketplace = new TestMarketplace
			{
				Poll = (count, cancellationToken) =>
				{
					if (count == 1)
					{
						firstStarted.TrySetResult();
						return first.Task;
					}
					secondStarted.TrySetResult();
					return second.Task.WaitAsync(cancellationToken);
				},
			};
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			try
			{
				catalog.Start();
				await firstStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Task<ToolCatalogRefreshResult> check = catalog.RequestUpdateAsync(CancellationToken.None);
				first.SetResult(Array.Empty<MarketplaceTool>());
				await secondStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.False(check.IsCompleted);
				second.SetResult(Array.Empty<MarketplaceTool>());
				Assert.Equal(ToolCatalogRefreshResult.Success, await check.WaitAsync(TimeSpan.FromSeconds(10)));
			}
			finally
			{
				first.TrySetResult(Array.Empty<MarketplaceTool>());
				second.TrySetResult(Array.Empty<MarketplaceTool>());
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task SupersededPollCannotCompleteManualCheckEvenWhenItReturnsWithoutCancellation(bool failSupersededSave)
		{
			int supersedeNextSave = 0;
			TaskCompletionSource replacementStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<IReadOnlyList<MarketplaceTool>> replacement = NewPoll();
			TestMarketplace marketplace = new TestMarketplace
			{
				Poll = (count, cancellationToken) =>
				{
					if (count < 3)
					{
						return Task.FromResult<IReadOnlyList<MarketplaceTool>>(Array.Empty<MarketplaceTool>());
					}
					replacementStarted.TrySetResult();
					return replacement.Task.WaitAsync(cancellationToken);
				},
			};
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("superseded-refresh-test");
			ToolCatalog? catalog = null;
			catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
				null, null, FileReference.Combine(_root, "Tools.json"), DirectoryReference.Combine(_root, "Tools"),
				stateWriter: (_, _, _) =>
				{
					if (Interlocked.Exchange(ref supersedeNextSave, 0) != 0)
					{
						catalog!.RequestUpdate();
						if (failSupersededSave)
						{
							throw new IOException("Superseded check could not save.");
						}
					}
					return Task.CompletedTask;
				});
			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(10));
				Interlocked.Exchange(ref supersedeNextSave, 1);
				Task<ToolCatalogRefreshResult> check = catalog.RequestUpdateAsync(CancellationToken.None);
				await replacementStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.False(check.IsCompleted);
				replacement.SetResult(Array.Empty<MarketplaceTool>());
				Assert.Equal(ToolCatalogRefreshResult.Success, await check.WaitAsync(TimeSpan.FromSeconds(10)));
			}
			finally
			{
				replacement.TrySetResult(Array.Empty<MarketplaceTool>());
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CancellingOneManualWaitDoesNotCancelAnotherWaitOrSharedPolling()
		{
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<IReadOnlyList<MarketplaceTool>> poll = NewPoll();
			TestMarketplace marketplace = new TestMarketplace
			{
				Poll = (_, cancellationToken) =>
				{
					started.TrySetResult();
					return poll.Task.WaitAsync(cancellationToken);
				},
			};
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			using CancellationTokenSource callerCancellation = new CancellationTokenSource();
			Task<ToolCatalogRefreshResult> first = catalog.RequestUpdateAsync(callerCancellation.Token);
			Task<ToolCatalogRefreshResult> second = catalog.RequestUpdateAsync(CancellationToken.None);
			catalog.Start();
			await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			callerCancellation.Cancel();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => first);
			Assert.False(second.IsCompleted);
			poll.SetResult(Array.Empty<MarketplaceTool>());
			Assert.Equal(ToolCatalogRefreshResult.Success, await second.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Equal(1, marketplace.PollCount);
		}

		[Fact]
		public async Task StoppingCatalogCancelsOutstandingChecksIncludingChecksBeforeStart()
		{
			await using ToolCatalog catalog = CreateCatalog();
			Task<ToolCatalogRefreshResult> first = catalog.RequestUpdateAsync(CancellationToken.None);
			Task<ToolCatalogRefreshResult> second = catalog.RequestUpdateAsync(CancellationToken.None);
			await catalog.StopAsync(CancellationToken.None);

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => first);
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => second);
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => catalog.RequestUpdateAsync(CancellationToken.None));
		}
	}
}
