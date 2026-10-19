// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Threading;
using Avalonia.VisualTree;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using FluentAvalonia.Styling;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolNoticeServiceTests : IDisposable
	{
		static readonly ToolSourceInfo s_source = new ToolSourceInfo(ToolSourceKind.External, "Test Marketplace");
		static readonly ToolNotice s_notice = new ToolNotice("Maintenance", "See [status](https://example.com/status).");
		readonly string _directory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ToolNoticeServiceTests), Guid.NewGuid().ToString("N"));
		readonly FakeClock _clock = new FakeClock();
		readonly FakeCatalog _catalog = new FakeCatalog();
		readonly FakeSource _source = new FakeSource();
		readonly List<ToolNotice> _displayed = new List<ToolNotice>();

		public void Dispose()
		{
			if (Directory.Exists(_directory))
			{
				Directory.Delete(_directory, recursive: true);
			}
		}

		ToolNoticeService CreateService(Func<string, ToolNotice, Task<bool>>? showNoticeAsync = null)
		{
			return new ToolNoticeService(_catalog, new[] { _source },
				new JsonConfig<ToolNoticeSettings>(new FileReference(Path.Combine(_directory, "ToolNotices.json"))),
				showNoticeAsync ?? ((_, notice) => { _displayed.Add(notice); return Task.FromResult(true); }),
				NullLogger<ToolNoticeService>.Instance, _clock);
		}

		FakeItem AddTool(string id = "installed", bool installed = true, ToolSourceInfo? source = null)
		{
			FakeItem item = new FakeItem
			{
				Id = new ToolId(id),
				Source = source ?? s_source,
				Current = installed ? new CurrentToolDeploymentInfo(ToolDeploymentId.Parse("000000000000000000000001"), "1.0", null, new ToolConfig()) : null
			};
			_catalog.ToolItems.Add(item);
			_source.Notices[item.Id] = s_notice;
			_catalog.RaiseChanged();
			return item;
		}

		[Fact]
		public async Task OneSourceRequestCoversAllInstalledToolsWithoutRefreshingDeployments()
		{
			FakeItem first = AddTool("first");
			FakeItem second = AddTool("second");
			FakeItem available = AddTool("available", installed: false);
			await using ToolNoticeService service = CreateService();

			await service.RefreshDueAsync(CancellationToken.None);

			Assert.Equal(1, _source.Requests);
			Assert.Equal(2, _displayed.Count);
			Assert.Equal(s_notice, service.GetNotice(first));
			Assert.Equal(s_notice, service.GetNotice(second));
			Assert.Null(service.GetNotice(available));
			Assert.Equal(0, _catalog.UpdateRequests);
		}

		[Fact]
		public async Task SourcesWithoutInstalledToolsAndDisabledSourcesDoNotPoll()
		{
			AddTool(installed: false);
			AddTool("horde", source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde"));
			await using ToolNoticeService service = CreateService();
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(0, _source.Requests);

			AddTool("external");
			_source.IsConfigured = false;
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(0, _source.Requests);
		}

		[Fact]
		public async Task DeploymentChangesDoNotCauseExtraPollsOrRepeatAlerts()
		{
			FakeItem item = AddTool();
			await using ToolNoticeService service = CreateService();
			await service.RefreshDueAsync(CancellationToken.None);
			item.Current = item.Current! with { Version = "2.0" };
			_catalog.RaiseChanged();
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(1, _source.Requests);

			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, _source.Requests);
			Assert.Single(_displayed);
		}

		[Fact]
		public async Task ChangedTitleOrBodyAlertsWithoutANewReleaseAndDeduplicatesAcrossRestarts()
		{
			FakeItem item = AddTool();
			await using (ToolNoticeService service = CreateService())
			{
				await service.RefreshDueAsync(CancellationToken.None);
			}
			await using ToolNoticeService restarted = CreateService();
			await restarted.RefreshDueAsync(CancellationToken.None);
			Assert.Single(_displayed);
			Assert.Equal(s_notice, restarted.GetNotice(item));

			_source.Notices[item.Id] = s_notice with { Body = "Maintenance is extended." };
			_clock.Advance(TimeSpan.FromSeconds(34));
			await restarted.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, _displayed.Count);
			_source.Notices[item.Id] = _source.Notices[item.Id] with { Title = "Service restored" };
			_clock.Advance(TimeSpan.FromSeconds(34));
			await restarted.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(3, _displayed.Count);
			Assert.Equal("1.0", item.Current!.Version);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task FailedOrUnauthenticatedPollsPreserveNoticesAndBackOff(bool signedOut)
		{
			FakeItem item = AddTool();
			await using ToolNoticeService service = CreateService();
			await service.RefreshDueAsync(CancellationToken.None);
			_source.ReadAsync = _ => signedOut
				? Task.FromResult<IReadOnlyDictionary<ToolId, ToolNotice>?>(null)
				: Task.FromException<IReadOnlyDictionary<ToolId, ToolNotice>?>(new IOException("Offline"));
			_source.RaiseChanged();
			await service.RefreshDueAsync(CancellationToken.None);
			_clock.Advance(TimeSpan.FromSeconds(40));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, _source.Requests);
			Assert.Equal(s_notice, service.GetNotice(item));
			Assert.Single(_displayed);

			_source.ReadAsync = null;
			_source.RaiseChanged();
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(3, _source.Requests);
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(4, _source.Requests);
		}

		[Fact]
		public async Task AuthoritativeClearRemovesNoticeAndAllowsTheSameMessageToBeReposted()
		{
			FakeItem item = AddTool();
			await using ToolNoticeService service = CreateService();
			await service.RefreshDueAsync(CancellationToken.None);
			_source.Notices.Clear();
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Null(service.GetNotice(item));

			_source.Notices[item.Id] = s_notice;
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, _displayed.Count);
		}

		[Fact]
		public async Task FailedDesktopDisplayIsRetriedWithoutHidingTheNotice()
		{
			FakeItem item = AddTool();
			int attempts = 0;
			await using ToolNoticeService service = CreateService((_, _) => Task.FromResult(++attempts > 1));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(s_notice, service.GetNotice(item));
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, attempts);
		}

		[Fact]
		public async Task UninstallDuringARequestDoesNotRestoreTheNoticeOrShowAnAlert()
		{
			FakeItem item = AddTool();
			TaskCompletionSource<IReadOnlyDictionary<ToolId, ToolNotice>?> response = new TaskCompletionSource<IReadOnlyDictionary<ToolId, ToolNotice>?>(TaskCreationOptions.RunContinuationsAsynchronously);
			_source.ReadAsync = _ => response.Task;
			await using ToolNoticeService service = CreateService();
			Task refresh = service.RefreshDueAsync(CancellationToken.None);
			item.Current = null;
			_catalog.RaiseChanged();
			response.SetResult(_source.Notices);
			await refresh;
			Assert.Null(service.GetNotice(item));
			Assert.Empty(_displayed);
			_clock.Advance(TimeSpan.FromMinutes(10));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(1, _source.Requests);
		}

		[Fact]
		public async Task ShutdownCancelsAndAwaitsAnInFlightRequest()
		{
			AddTool();
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource cancelled = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			_source.ReadAsync = async cancellationToken =>
			{
				started.SetResult();
				try
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				}
				finally
				{
					cancelled.SetResult();
				}
				return _source.Notices;
			};
			ToolNoticeService service = CreateService();
			try
			{
				service.Start();
				await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			}
			finally
			{
				await service.DisposeAsync();
			}
			Assert.True(cancelled.Task.IsCompleted);
			Assert.Empty(_displayed);
		}

		[Fact]
		public void PollingJitterAndFailureBackoffAreBounded()
		{
			Assert.Equal(TimeSpan.FromSeconds(27), ToolNoticeService.GetPollDelay(0, 0));
			Assert.Equal(TimeSpan.FromSeconds(33), ToolNoticeService.GetPollDelay(0, 1));
			Assert.Equal(TimeSpan.FromSeconds(60), ToolNoticeService.GetPollDelay(1, 0.5));
			Assert.Equal(TimeSpan.FromSeconds(120), ToolNoticeService.GetPollDelay(2, 0.5));
			Assert.Equal(TimeSpan.FromMinutes(5), ToolNoticeService.GetPollDelay(100, 1));
			Assert.Equal(TimeSpan.FromSeconds(270), ToolNoticeService.GetPollDelay(100, 0));
		}

		[Fact]
		public async Task CancellationAfterShowingOneNoticeStillPersistsItsAcknowledgement()
		{
			AddTool("first");
			AddTool("second");
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			await using (ToolNoticeService service = CreateService((_, notice) =>
			{
				_displayed.Add(notice);
				cancellation.Cancel();
				return Task.FromResult(true);
			}))
			{
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => service.RefreshDueAsync(cancellation.Token));
			}
			Assert.Single(_displayed);
			await using ToolNoticeService restarted = CreateService();
			await restarted.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, _displayed.Count);
		}

		[Fact]
		public async Task CorruptSettingsArePreservedWhileSessionDeduplicationStillWorks()
		{
			AddTool();
			Directory.CreateDirectory(_directory);
			string settingsFile = Path.Combine(_directory, "ToolNotices.json");
			File.WriteAllText(settingsFile, "broken settings");
			await using ToolNoticeService service = CreateService();
			await service.RefreshDueAsync(CancellationToken.None);
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Single(_displayed);
			Assert.Equal("broken settings", File.ReadAllText(settingsFile));
		}

		[AvaloniaFact]
		public async Task ToolViewModelKeepsDisplayedNoticesAccessibleAndRemovesClearedNotices()
		{
			FakeItem item = AddTool();
			await using ToolNoticeService service = CreateService();
			using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, _catalog, notices: service);
			await service.RefreshDueAsync(CancellationToken.None);
			Dispatcher.UIThread.RunJobs();
			Assert.True(viewModel.ShowNotice);
			Assert.Equal(s_notice.Title, viewModel.NoticeTitle);
			Assert.Single(_displayed);

			_source.Notices.Clear();
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Dispatcher.UIThread.RunJobs();
			Assert.False(viewModel.ShowNotice);
		}

		sealed class FakeClock : TimeProvider
		{
			DateTimeOffset _now = DateTimeOffset.UnixEpoch;
			public override DateTimeOffset GetUtcNow() => _now;
			public void Advance(TimeSpan delay) => _now += delay;
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task NoticeButtonsFitBothLayoutsAndDoNotAppearOnUninstalledTools(bool gridView)
		{
			FakeItem installed = AddTool();
			AddTool("available", installed: false);
			_source.Notices[installed.Id] = s_notice with { Title = new string('W', 120) };
			await using ToolNoticeService service = CreateService();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(_catalog, NullToolExtensionManager.Instance, null, notices: service) { IsGridView = gridView };
			using ToolsView view = new ToolsView { DataContext = viewModel };
			Window window = new Window { Width = 900, Height = 500 };
			window.Styles.Add(new FluentAvaloniaTheme());
			window.Content = view;
			try
			{
				window.Show();
				await service.RefreshDueAsync(CancellationToken.None);
				Dispatcher.UIThread.RunJobs();
				window.UpdateLayout();
				Assert.True(viewModel.FilteredItems.Single(item => item.Item == installed).ShowNotice);
				Button[] noticeButtons = view.GetVisualDescendants().OfType<Button>().Where(control => control.Classes.Contains("ToolNotice")).ToArray();
				Assert.NotEmpty(noticeButtons);
				Button button = Assert.Single(noticeButtons.Where(control => control.IsVisible && control.Bounds.Height > 0));
				Border card = button.GetVisualAncestors().OfType<Border>().First(border => border.Classes.Contains(gridView ? "ToolTile" : "ToolCard"));
				Point? position = button.TranslatePoint(default, card);
				Assert.True(position.HasValue);
				Assert.True(button.Bounds.Width > 0 && button.Bounds.Height > 0);
				Assert.True(position.Value.X >= 0 && position.Value.X + button.Bounds.Width <= card.Bounds.Width);
				Assert.True(position.Value.Y >= 0 && position.Value.Y + button.Bounds.Height <= card.Bounds.Height);
				Assert.Equal(_source.Notices[installed.Id].Title, ToolTip.GetTip(button));
			}
			finally
			{
				window.Close();
			}
		}

		sealed class FakeSource : IToolNoticeSource
		{
			public ToolSourceInfo Source => s_source;
			public bool IsConfigured { get; set; } = true;
			public Dictionary<ToolId, ToolNotice> Notices { get; } = new Dictionary<ToolId, ToolNotice>();
			public Func<CancellationToken, Task<IReadOnlyDictionary<ToolId, ToolNotice>?>>? ReadAsync { get; set; }
			public int Requests { get; private set; }
			public event Action? OnStateChanged;
			public void RaiseChanged() => OnStateChanged?.Invoke();
			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken) => throw new InvalidOperationException("Notices must not refresh deployments.");
			public Task<IReadOnlyDictionary<ToolId, ToolNotice>?> GetNoticesAsync(CancellationToken cancellationToken)
			{
				Requests++;
				return ReadAsync?.Invoke(cancellationToken) ?? Task.FromResult<IReadOnlyDictionary<ToolId, ToolNotice>?>(Notices);
			}
		}

		sealed class FakeCatalog : IToolCatalog
		{
			public List<IToolCatalogItem> ToolItems { get; } = new List<IToolCatalogItem>();
			public IReadOnlyList<IToolCatalogItem> Items => ToolItems;
			public Task InitialRefreshCompletedTask => Task.CompletedTask;
			public bool AutoUpdate { get; set; }
			public int UpdateRequests { get; private set; }
			public event Action? OnItemsChanged;
			public void RaiseChanged() => OnItemsChanged?.Invoke();
			public Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				RequestUpdate();
				return Task.FromResult(ToolCatalogRefreshResult.Success);
			}

			public void RequestUpdate() => UpdateRequests++;
			public void SetPinned(ToolId id, bool pinned) { }
		}

		[Fact]
		public async Task ExternalNoticeEligibilitySurvivesUnknownAndSelfUpdateButEndsOnAbsence()
		{
			FakeItem item = AddTool(installed: false);
			item.ToolOwned = ExternalNoticeState(ExternalToolPresence.Present, ExternalToolPresence.Present);
			_catalog.RaiseChanged();
			await using ToolNoticeService service = CreateService();
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(s_notice, service.GetNotice(item));
			Assert.Single(_displayed);
			item.ToolOwned = ExternalNoticeState(ExternalToolPresence.Unknown, ExternalToolPresence.Present);
			_catalog.RaiseChanged();
			Assert.Equal(s_notice, service.GetNotice(item));
			item.ToolOwned = ExternalNoticeState(ExternalToolPresence.Present, ExternalToolPresence.Present) with
			{
				Observation = new ExternalToolObservation(ExternalToolPresence.Present, Version: "999.0", LastConfirmedPresence: ExternalToolPresence.Present),
			};
			_catalog.RaiseChanged();
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Single(_displayed);
			item.ToolOwned = ExternalNoticeState(ExternalToolPresence.Absent, ExternalToolPresence.Absent);
			_catalog.RaiseChanged();
			Assert.Null(service.GetNotice(item));
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task UnknownExternalInstallationWithoutConfirmedPresenceDoesNotPollNotices()
		{
			FakeItem item = AddTool(installed: false);
			item.ToolOwned = ExternalNoticeState(ExternalToolPresence.Unknown, ExternalToolPresence.Unknown);
			await using ToolNoticeService service = CreateService();
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(0, _source.Requests);
			Assert.Null(service.GetNotice(item));
			Assert.Empty(_displayed);
		}

		[Fact]
		public async Task InFlightExternalNoticeCannotRestoreEligibilityAfterConfirmedAbsence()
		{
			FakeItem item = AddTool(installed: false);
			item.ToolOwned = ExternalNoticeState(ExternalToolPresence.Present, ExternalToolPresence.Present);
			TaskCompletionSource<IReadOnlyDictionary<ToolId, ToolNotice>?> response = new TaskCompletionSource<IReadOnlyDictionary<ToolId, ToolNotice>?>(TaskCreationOptions.RunContinuationsAsynchronously);
			_source.ReadAsync = _ => response.Task;
			await using ToolNoticeService service = CreateService();
			Task refresh = service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(1, _source.Requests);
			item.ToolOwned = ExternalNoticeState(ExternalToolPresence.Absent, ExternalToolPresence.Absent);
			_catalog.RaiseChanged();
			response.SetResult(new Dictionary<ToolId, ToolNotice> { [item.Id] = s_notice });
			await refresh;
			Assert.Empty(_displayed);
			Assert.Null(service.GetNotice(item));
		}

		static ToolOwnedToolInfo ExternalNoticeState(ExternalToolPresence presence, ExternalToolPresence confirmed)
			=> new ToolOwnedToolInfo("Fixture Owner", "revision", new ExternalToolObservation(presence, LastConfirmedPresence: confirmed), true, null);

		sealed class FakeItem : IToolCatalogItem
		{
			public ToolId Id { get; init; }
			public string Name => Id.ToString();
			public string Description => String.Empty;
			public ToolDeploymentInfo? Latest => Current;
			public bool IsInstallReady => true;
			public CurrentToolDeploymentInfo? Current { get; set; }
			public ToolOwnedToolInfo? ToolOwned { get; set; }
			public PendingToolDeploymentInfo? Pending => null;
			public ToolSourceInfo? Source { get; init; }
			public IReadOnlyList<string> DependencyNames => Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames => Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions => Array.Empty<ToolExtensionInfo>();
			public bool IsPinned => false;
			public int PinOrder => 0;
			public event Action? OnItemChanged { add { } remove { } }
			public void Cancel() { }
			public void Install() { }
			public void Uninstall() { }
			public void Run() { }
			public void OpenDirectory() { }
		}
	}
}
