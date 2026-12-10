// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
using DesktopNotifications;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using FluentAvalonia.Styling;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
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
				CreateSettings(),
				showNoticeAsync ?? ((_, notice) => { _displayed.Add(notice); return Task.FromResult(true); }),
				NullLogger<ToolNoticeService>.Instance, _clock);
		}

		JsonConfig<ToolNoticeSettings> CreateSettings()
		{
			return new JsonConfig<ToolNoticeSettings>(new FileReference(Path.Combine(_directory, "ToolNotices.json")));
		}

		static void StartNativeNotifications(ToolboxNotificationManager manager, ToolNoticePresentationTests.FakeToastPlatform native)
		{
			ToolNoticePresentationTests.FakeNotificationManager platform = new ToolNoticePresentationTests.FakeNotificationManager();
			platform.DisplayCompletion.SetResult();
			Assert.True(manager.Start(true, () => platform, () => new ActionableNotificationBackend(native,
				manager.HandleActionableNotificationActivation, manager.HandleNativeToolNoticeFailure, NullLogger<ToolboxNotificationManager>.Instance)));
		}

		FakeItem AddTool(string id = "installed", bool installed = true, ToolSourceInfo? source = null, string? name = null)
		{
			FakeItem item = new FakeItem
			{
				Id = new ToolId(id),
				Source = source ?? s_source,
				DisplayName = name,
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
		public async Task FailureBeforeTheDisplayTaskCompletesCannotAcknowledgeTheNotice()
		{
			FakeItem item = AddTool();
			JsonConfig<ToolNoticeSettings> settings = CreateSettings();
			int attempts = 0;
			await using ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, settings,
				(_, _, _, failed) =>
				{
					if (++attempts == 1)
					{
						failed();
					}
					return Task.FromResult(true);
				}, _ => { }, NullLogger<ToolNoticeService>.Instance, _clock);
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Empty(settings.Current.DisplayedNotices);
			Assert.Equal(s_notice, service.GetNotice(item));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(1, attempts);
			Assert.Equal(1, _source.Requests);
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, attempts);
			Assert.Equal(s_notice, Assert.Single(settings.Current.DisplayedNotices).Value);
		}

		[Fact]
		public async Task NativeFailureAfterSubmissionRetriesOnlyItsOwnAcknowledgement()
		{
			AddTool("first");
			AddTool("second");
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			ToolNoticePresentationTests.FakeToastPlatform native = new ToolNoticePresentationTests.FakeToastPlatform();
			StartNativeNotifications(manager, native);
			JsonConfig<ToolNoticeSettings> settings = CreateSettings();
			await using ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, settings,
				manager.ShowToolNoticeAsync, manager.InvalidateToolNotice, NullLogger<ToolNoticeService>.Instance, _clock);
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, settings.Current.DisplayedNotices.Count);
			ActionableToast failed = native.Shown.Single(toast => toast.Notification.Title == "first: Maintenance");
			native.Fail(failed);
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Single(native.Shown.Where(toast => toast.Notification.Title == "first: Maintenance"));
			Assert.Equal(1, _source.Requests);
			Assert.Single(settings.Current.DisplayedNotices);
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, native.Shown.Count(toast => toast.Notification.Title == "first: Maintenance"));
			Assert.Single(native.Shown.Where(toast => toast.Notification.Title == "second: Maintenance"));
			Assert.Equal(2, settings.Current.DisplayedNotices.Count);
		}

		[Fact]
		public async Task RepeatedNativeDisplayFailuresRespectThePollDelay()
		{
			FakeItem item = AddTool();
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			ToolNoticePresentationTests.FakeToastPlatform native = new ToolNoticePresentationTests.FakeToastPlatform { FailsDuringShow = true };
			StartNativeNotifications(manager, native);
			JsonConfig<ToolNoticeSettings> settings = CreateSettings();
			await using ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, settings,
				manager.ShowToolNoticeAsync, manager.InvalidateToolNotice, NullLogger<ToolNoticeService>.Instance, _clock);
			await service.RefreshDueAsync(CancellationToken.None);
			for (int attempt = 0; attempt < 3; attempt++)
			{
				await service.RefreshDueAsync(CancellationToken.None);
			}
			_clock.Advance(TimeSpan.FromSeconds(26));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(1, _source.Requests);
			Assert.Single(native.Shown);
			Assert.Empty(settings.Current.DisplayedNotices);
			Assert.Equal(s_notice, service.GetNotice(item));
			_clock.Advance(TimeSpan.FromSeconds(8));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, _source.Requests);
			Assert.Equal(2, native.Shown.Count);
			Assert.Empty(settings.Current.DisplayedNotices);
		}

		[Fact]
		public async Task QueuedNativeFailureIsPersistedWhenItsSourceIsUnavailable()
		{
			FakeItem first = AddTool("first");
			AddTool("second");
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			ToolNoticePresentationTests.FakeToastPlatform native = new ToolNoticePresentationTests.FakeToastPlatform();
			StartNativeNotifications(manager, native);
			await using (ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, CreateSettings(), manager, NullLogger<ToolNoticeService>.Instance))
			{
				await service.RefreshDueAsync(CancellationToken.None);
				native.Fail(native.Shown.Single(toast => toast.Notification.Title == "first: Maintenance"));
				_source.ReadAsync = _ => Task.FromResult<IReadOnlyDictionary<ToolId, ToolNotice>?>(null);
				_source.RaiseChanged();
				await service.RefreshDueAsync(CancellationToken.None);
				Assert.Equal(2, _source.Requests);
				JsonConfig<ToolNoticeSettings> persisted = CreateSettings();
				persisted.LoadSettings(throwOnError: true);
				Assert.Equal($"{s_source.Kind}:{s_source.Detail}:second", Assert.Single(persisted.Current.DisplayedNotices).Key);
				Assert.Equal(s_notice, service.GetNotice(first));
			}
			_source.ReadAsync = null;
			await using ToolNoticeService restarted = new ToolNoticeService(_catalog, new[] { _source }, CreateSettings(), manager, NullLogger<ToolNoticeService>.Instance);
			await restarted.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, native.Shown.Count(toast => toast.Notification.Title == "first: Maintenance"));
			Assert.Single(native.Shown.Where(toast => toast.Notification.Title == "second: Maintenance"));
		}

		[Fact]
		public async Task FailedReplacementDoesNotRetainThePreviousNoticeAcknowledgement()
		{
			FakeItem first = AddTool("first");
			AddTool("second");
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			ToolNoticePresentationTests.FakeToastPlatform native = new ToolNoticePresentationTests.FakeToastPlatform();
			StartNativeNotifications(manager, native);
			JsonConfig<ToolNoticeSettings> settings = CreateSettings();
			await using ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, settings,
				manager.ShowToolNoticeAsync, manager.InvalidateToolNotice, NullLogger<ToolNoticeService>.Instance, _clock);
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, settings.Current.DisplayedNotices.Count);

			ToolNotice replacement = s_notice with { Title = "Replacement", Body = "Updated maintenance." };
			_source.Notices[first.Id] = replacement;
			_source.RaiseChanged();
			native.FailsDuringShow = true;
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal($"{s_source.Kind}:{s_source.Detail}:second", Assert.Single(settings.Current.DisplayedNotices).Key);
			Assert.Equal(replacement, service.GetNotice(first));

			native.FailsDuringShow = false;
			_source.Notices[first.Id] = s_notice;
			_source.RaiseChanged();
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, native.Shown.Count(toast => toast.Notification.Title == "first: Maintenance"));
			Assert.Single(native.Shown.Where(toast => toast.Notification.Title == "first: Replacement"));
			Assert.Single(native.Shown.Where(toast => toast.Notification.Title == "second: Maintenance"));
			Assert.Equal(2, settings.Current.DisplayedNotices.Count);
			Assert.Equal(s_notice, settings.Current.DisplayedNotices[$"{s_source.Kind}:{s_source.Detail}:first"]);
		}

		[Fact]
		public async Task AnOlderFailureCannotOverwriteTheFailureOfItsReplacement()
		{
			FakeItem first = AddTool("first");
			AddTool("second");
			JsonConfig<ToolNoticeSettings> settings = CreateSettings();
			ToolNotice replacement = s_notice with { Body = "Updated maintenance." };
			Action? originalFailure = null;
			Action? replacementFailure = null;
			await using ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, settings,
				(_, name, notice, failed) =>
				{
					if (name == "first")
					{
						if (notice == s_notice)
						{
							originalFailure = failed;
						}
						else
						{
							replacementFailure = failed;
						}
					}
					return Task.FromResult(true);
				}, _ => { }, NullLogger<ToolNoticeService>.Instance, _clock);
			await service.RefreshDueAsync(CancellationToken.None);
			_source.Notices[first.Id] = replacement;
			_source.RaiseChanged();
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.IsType<Action>(replacementFailure)();
			Assert.IsType<Action>(originalFailure)();
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, _source.Requests);
			Assert.Equal($"{s_source.Kind}:{s_source.Detail}:second", Assert.Single(settings.Current.DisplayedNotices).Key);
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(replacement, settings.Current.DisplayedNotices[$"{s_source.Kind}:{s_source.Detail}:first"]);
			Assert.Equal(2, settings.Current.DisplayedNotices.Count);
		}

		[Fact]
		public async Task FailureForAnOldNoticeCannotRemoveItsReplacementAcknowledgement()
		{
			FakeItem item = AddTool();
			JsonConfig<ToolNoticeSettings> settings = CreateSettings();
			Action? oldFailure = null;
			int attempts = 0;
			await using ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, settings,
				(_, _, _, failed) =>
				{
					if (++attempts == 1)
					{
						oldFailure = failed;
					}
					return Task.FromResult(true);
				}, _ => { }, NullLogger<ToolNoticeService>.Instance, _clock);
			await service.RefreshDueAsync(CancellationToken.None);
			ToolNotice replacement = s_notice with { Body = "The maintenance is complete." };
			_source.Notices[item.Id] = replacement;
			_source.RaiseChanged();
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.IsType<Action>(oldFailure)();
			_clock.Advance(TimeSpan.FromSeconds(34));
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.Equal(2, attempts);
			Assert.Equal(replacement, Assert.Single(settings.Current.DisplayedNotices).Value);
		}

		[Fact]
		public async Task CollidingDisplayNamesKeepSeparateNativeRoutesAndClearTheCorrectTool()
		{
			FakeItem first = AddTool("first", name: "Shared tool");
			FakeItem second = AddTool("second", name: "Shared tool");
			ToolNotice secondNotice = s_notice with { Body = "Second tool notice" };
			_source.Notices[second.Id] = secondNotice;
			int activations = 0;
			await using (ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance))
			{
				ToolNoticePresentationTests.FakeToastPlatform native = new ToolNoticePresentationTests.FakeToastPlatform();
				StartNativeNotifications(manager, native);
				TaskCompletionSource<ToolNotice> clicked = new TaskCompletionSource<ToolNotice>(TaskCreationOptions.RunContinuationsAsynchronously);
				manager.OnToolNoticeActivated += (_, notice) =>
				{
					Interlocked.Increment(ref activations);
					clicked.TrySetResult(notice);
				};
				await using ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, CreateSettings(), manager, NullLogger<ToolNoticeService>.Instance);
				await service.RefreshDueAsync(CancellationToken.None);
				Assert.Equal(2, native.Shown.Count);
				Assert.Empty(native.Removed);
				_source.Notices.Remove(first.Id);
				_source.RaiseChanged();
				await service.RefreshDueAsync(CancellationToken.None);
				await native.RemovalCompleted.Task.WaitAsync(TimeSpan.FromSeconds(10));
				ActionableToast stale = Assert.Single(native.Removed);
				ActionableToast current = native.Shown.Single(toast => !ReferenceEquals(toast, stale));
				native.Activate(stale.BodyArgument);
				native.Activate(current.BodyArgument);
				await manager.WaitForActionableNotificationOperationsAsync().WaitAsync(TimeSpan.FromSeconds(10));
				Assert.Same(secondNotice, await clicked.Task.WaitAsync(TimeSpan.FromSeconds(10)));
				Assert.Equal(1, Volatile.Read(ref activations));
			}
			Assert.Equal(1, Volatile.Read(ref activations));
		}

		[Fact]
		public async Task UninstallAndServiceShutdownRetireOnlyTheirOwnedNativeNotices()
		{
			FakeItem first = AddTool("first");
			FakeItem second = AddTool("second");
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			ToolNoticePresentationTests.FakeToastPlatform native = new ToolNoticePresentationTests.FakeToastPlatform();
			StartNativeNotifications(manager, native);
			Assert.True(await manager.ShowActionableNotificationAsync("unrelated", "Unrelated", "Other owner", Array.Empty<ToolboxNotificationAction>(), _ => Task.CompletedTask));
			ActionableToast unrelated = Assert.Single(native.Shown);
			TaskCompletionSource firstRemoved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource secondRemoved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			native.RemovedNotification += toast =>
			{
				if (toast.Notification.Title == "first: Maintenance")
				{
					firstRemoved.TrySetResult();
				}
				else if (toast.Notification.Title == "second: Maintenance")
				{
					secondRemoved.TrySetResult();
				}
			};
			await using (ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, CreateSettings(), manager, NullLogger<ToolNoticeService>.Instance))
			{
				await service.RefreshDueAsync(CancellationToken.None);
				first.Current = null;
				_catalog.RaiseChanged();
				await firstRemoved.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.Null(service.GetNotice(first));
				Assert.Equal(s_notice, service.GetNotice(second));
				Assert.Single(native.Removed);
			}
			await secondRemoved.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(2, native.Removed.Count);
			Assert.DoesNotContain(unrelated, native.Removed);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task UninstallAndClearRetireLegacyToolNoticeRoutes(bool uninstall)
		{
			FakeItem first = AddTool("first", name: "Shared tool");
			FakeItem second = AddTool("second", name: "Shared tool");
			ToolNotice secondNotice = s_notice with { Body = "Second tool notice" };
			_source.Notices[second.Id] = secondNotice;
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			ToolNoticePresentationTests.FakeNotificationManager platform = new ToolNoticePresentationTests.FakeNotificationManager();
			platform.DisplayCompletion.SetResult();
			Assert.True(manager.Start(true, () => platform, () => null));
			List<ToolNotice> opened = new List<ToolNotice>();
			manager.OnToolNoticeActivated += (_, notice) => opened.Add(notice);
			JsonConfig<ToolNoticeSettings> settings = CreateSettings();
			await using ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, settings,
				manager.ShowToolNoticeAsync, manager.InvalidateToolNotice, NullLogger<ToolNoticeService>.Instance, _clock);
			await service.RefreshDueAsync(CancellationToken.None);
			Notification[] shown = platform.Shown.ToArray();
			Assert.Equal(2, shown.Length);
			if (uninstall)
			{
				first.Current = null;
				_catalog.RaiseChanged();
			}
			else
			{
				_source.Notices.Remove(first.Id);
				_source.RaiseChanged();
			}
			await service.RefreshDueAsync(CancellationToken.None);
			await manager.WaitForActionableNotificationOperationsAsync().WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Same(shown[0], Assert.Single(platform.Hidden));
			Assert.Equal(uninstall ? 2 : 1, settings.Current.DisplayedNotices.Count);
			platform.Activate(shown[0], ToolboxNotificationManager.ActionableOpenActionId);
			Assert.Empty(opened);
			platform.Activate(shown[1], ToolboxNotificationManager.ActionableOpenActionId);
			Assert.Same(secondNotice, Assert.Single(opened));
		}

		[Fact]
		public async Task UninstallDuringDisplayCannotRetainANativeRouteOrAcknowledgeTheNotice()
		{
			FakeItem item = AddTool();
			JsonConfig<ToolNoticeSettings> settings = CreateSettings();
			List<string> invalidated = new List<string>();
			HashSet<string> activeRoutes = new HashSet<string>(StringComparer.Ordinal);
			await using ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, settings,
				(key, _, _, _) =>
				{
					item.Current = null;
					_catalog.RaiseChanged();
					activeRoutes.Add(key);
					return Task.FromResult(true);
				}, key => { invalidated.Add(key); activeRoutes.Remove(key); }, NullLogger<ToolNoticeService>.Instance, _clock);
			await service.RefreshDueAsync(CancellationToken.None);
			Assert.NotEmpty(invalidated);
			Assert.All(invalidated, key => Assert.Equal($"{s_source.Kind}:{s_source.Detail}:{item.Id}", key));
			Assert.Empty(activeRoutes);
			Assert.Empty(settings.Current.DisplayedNotices);
			Assert.Null(service.GetNotice(item));
		}

		[Fact]
		public async Task QueuedFailureIsPersistedWhenTheServiceShutsDown()
		{
			AddTool();
			JsonConfig<ToolNoticeSettings> settings = CreateSettings();
			Action? failure = null;
			await using (ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, settings,
				(_, _, _, failed) =>
				{
					failure = failed;
					return Task.FromResult(true);
				}, _ => { }, NullLogger<ToolNoticeService>.Instance, _clock))
			{
				await service.RefreshDueAsync(CancellationToken.None);
				Assert.IsType<Action>(failure)();
				Assert.Single(settings.Current.DisplayedNotices);
			}
			JsonConfig<ToolNoticeSettings> persisted = CreateSettings();
			persisted.LoadSettings(throwOnError: true);
			Assert.Empty(persisted.Current.DisplayedNotices);
		}

		[Fact]
		public async Task DisplayFailureDuringShutdownRetirementIsPersisted()
		{
			AddTool();
			JsonConfig<ToolNoticeSettings> settings = CreateSettings();
			Action? failure = null;
			await using (ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, settings,
				(_, _, _, failed) =>
				{
					failure = failed;
					return Task.FromResult(true);
				}, _ => Assert.IsType<Action>(failure)(), NullLogger<ToolNoticeService>.Instance, _clock))
			{
				await service.RefreshDueAsync(CancellationToken.None);
				Assert.Single(settings.Current.DisplayedNotices);
			}
			JsonConfig<ToolNoticeSettings> persisted = CreateSettings();
			persisted.LoadSettings(throwOnError: true);
			Assert.Empty(persisted.Current.DisplayedNotices);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PendingNativeDisplayFailureIsPersistedBeforeShutdownFinishes(bool pauseBeforeBackendDelivery)
		{
			AddTool("first");
			AddTool("second");
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			ToolNoticePresentationTests.FakeToastPlatform native = new ToolNoticePresentationTests.FakeToastPlatform();
			StartNativeNotifications(manager, native);
			TaskCompletionSource failurePaused = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource allowFailure = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ToolNoticeService service = new ToolNoticeService(_catalog, new[] { _source }, CreateSettings(), manager, NullLogger<ToolNoticeService>.Instance);
			Task? failure = null;
			Task? shutdown = null;
			try
			{
				await service.RefreshDueAsync(CancellationToken.None);
				ActionableToast failed = native.Shown.Single(toast => toast.Notification.Title == "first: Maintenance");
				void PauseFailure(ActionableToast toast)
				{
					if (ReferenceEquals(toast, failed))
					{
						failurePaused.TrySetResult();
						allowFailure.Task.GetAwaiter().GetResult();
					}
				}
				if (pauseBeforeBackendDelivery)
				{
					native.FailureCaptured += PauseFailure;
				}
				else
				{
					native.RemovedNotification += PauseFailure;
				}
				failure = Task.Run(() => native.Fail(failed));
				await failurePaused.Task.WaitAsync(TimeSpan.FromSeconds(10));
				shutdown = service.DisposeAsync().AsTask();
				await shutdown.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.False(failure.IsCompleted);
				JsonConfig<ToolNoticeSettings> persisted = CreateSettings();
				persisted.LoadSettings(throwOnError: true);
				Assert.Equal($"{s_source.Kind}:{s_source.Detail}:second", Assert.Single(persisted.Current.DisplayedNotices).Key);
			}
			finally
			{
				allowFailure.TrySetResult();
				try
				{
					if (failure != null)
					{
						await failure.WaitAsync(TimeSpan.FromSeconds(10));
					}
				}
				finally
				{
					shutdown ??= service.DisposeAsync().AsTask();
					await shutdown.WaitAsync(TimeSpan.FromSeconds(10));
				}
			}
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
			public string? DisplayName { get; init; }
			public string Name => DisplayName ?? Id.ToString();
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
