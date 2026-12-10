// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Avalonia.Controls;
using Avalonia.VisualTree;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the journeys list's two-tier row model (Phase 3.1): opening the view scans the on-disk history off the
	/// coordinator's <c>History</c> and maps each summary into a lightweight <see cref="JourneySummaryViewModel"/> row
	/// (no <c>output.log</c> read, no reconstruction); a live/active journey stays a full <see cref="JourneyViewModel"/>
	/// and is not duplicated by its on-disk summary (dedupe by id); the list orders active rows above historical
	/// (newest first) and a live row's times come from the journey's own lifecycle stamps; a per-id
	/// <c>HistoryChanged</c> keeps a row current without a parallel rebuild; and rows release their subscriptions when
	/// removed/disposed.
	/// </summary>
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class JourneysViewModelTests
	{
		[AvaloniaFact]
		public void A_journeys_page_without_a_launcher_disables_log_actions()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("log-without-launcher");
			Assert.True(journey.TryTransition(JourneyState.Running));
			coordinator.AddActive(journey);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneyViewModel row = Assert.IsType<JourneyViewModel>(Assert.Single(owner.Journeys.Items));
			using JourneyViewModel clone = row.CloneForWindow();
			Assert.False(row.CanOpenLog);
			Assert.False(clone.CanOpenLog);
		}

		[AvaloniaFact]
		public void An_empty_journeys_page_without_a_launcher_disables_its_folder_button()
		{
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(new FakeJourneysCoordinator());
			JourneysView view = new JourneysView { DataContext = owner.Journeys };
			Window window = new Window { Width = 800, Height = 600, Content = view };
			try
			{
				window.Show();
				Button folder = Assert.Single(view.GetVisualDescendants().OfType<Button>(),
					button => button.Content is string text && text.StartsWith("Open journeys location", StringComparison.Ordinal));
				Assert.True(owner.Journeys.ShowEmptyState);
				Assert.False(owner.Journeys.CanOpenJourneysLocation);
				Assert.True(folder.IsVisible);
				Assert.False(folder.IsEnabled);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void Opening_a_log_requires_a_supplied_action_and_clones_keep_that_action(bool hasAction)
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("log-action");
			List<string> opened = new List<string>();
			using JourneyViewModel row = new JourneyViewModel(coordinator, journey, openLog: hasAction ? opened.Add : null);
			using JourneyViewModel clone = row.CloneForWindow();
			Assert.False(row.CanOpenLog);
			Assert.False(clone.CanOpenLog);
			Assert.True(journey.TryTransition(JourneyState.Running));
			Assert.Equal(hasAction, row.CanOpenLog);
			Assert.Equal(hasAction, clone.CanOpenLog);
			row.OpenLogLocation();
			clone.OpenLogLocation();
			Assert.Equal(hasAction ? new[] { journey.Id, journey.Id } : Array.Empty<string>(), opened);
		}

		[AvaloniaFact]
		public void Coalesced_notifications_preserve_all_journey_ids_and_refresh_each_rows_current_state()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			Journey first = MakeJourney("first");
			Journey second = MakeJourney("second");
			coordinator.AddActive(first);
			coordinator.AddActive(second);
			Action<Journey> signal = Assert.IsType<Action<Journey>>(coordinator.CaptureJourneyAdded());
			signal(second);
			Assert.Equal(new[] { "first", "second" }, owner.Journeys.Items.Select(row => row.Id));
			JourneyViewModel firstRow = Assert.IsType<JourneyViewModel>(owner.Journeys.Find(first.Id));
			List<string?> changed = new List<string?>();
			firstRow.PropertyChanged += (_, args) => changed.Add(args.PropertyName);
			Assert.True(first.TryTransition(JourneyState.Running));
			coordinator.RaiseStateChanged(second);
			Assert.Contains(nameof(JourneyViewModel.State), changed);
			Assert.Equal(JourneyState.Running, firstRow.State);
			signal(second);
			Assert.Equal(2, owner.Journeys.Items.Count);
			Assert.Same(firstRow, owner.Journeys.Find(first.Id));
		}

		[AvaloniaFact]
		public void Sidebar_control_preserves_detail_selection_during_live_updates()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey live = MakeJourney("live");
			coordinator.AddActive(live);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			FluentAvalonia.Styling.FluentAvaloniaTheme theme = new FluentAvalonia.Styling.FluentAvaloniaTheme();
			Avalonia.Application.Current!.Styles.Add(theme);
			using UnrealOnboardSettingsPage page = new UnrealOnboardSettingsPage { DataContext = owner };
			Window window = new Window { Width = 800, Height = 600, Content = page };
			try
			{
				window.Show();
				ItemsControl sidebar = page.FindControl<ItemsControl>("SidebarJourneys")!;
				Assert.False(sidebar.IsVisible);
				owner.NavigateToJourneysCommand.Execute(null);
				window.UpdateLayout();
				Assert.True(sidebar.IsVisible);
				Button child = Assert.Single(sidebar.GetVisualDescendants().OfType<Button>());
				child.Command!.Execute(child.CommandParameter);
				Assert.Equal(1, owner.SurfaceIndex);
				Assert.False(owner.Journeys.IsHistoryVisible);
				live.MarkStarted(DateTimeOffset.UtcNow);
				coordinator.RaiseStateChanged(live);
				Assert.True(owner.Journeys.SelectedJourney!.IsNavigationSelected);
				owner.NavigateToJourneysCommand.Execute(null);
				coordinator.RaiseJourneyAdded(MakeJourney("next"));
				Assert.True(owner.Journeys.IsHistoryVisible);
				Assert.All(owner.Journeys.Items, row => Assert.False(row.IsNavigationSelected));
				owner.NavigateToCatalogCommand.Execute(null);
				Assert.False(sidebar.IsVisible);
			}
			finally
			{
				window.Close();
				Avalonia.Application.Current!.Styles.Remove(theme);
			}
		}

		[AvaloniaFact]
		public async Task Cached_page_keeps_journey_details_visible_when_switching_host_tabs()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey previous = MakeJourney("previous");
			Journey live = MakeJourney("live");
			coordinator.AddActive(previous);
			coordinator.AddActive(live);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			owner.Journeys.MinShimmerMs = 0;
			FluentAvalonia.Styling.FluentAvaloniaTheme theme = new FluentAvalonia.Styling.FluentAvaloniaTheme();
			Avalonia.Application.Current!.Styles.Add(theme);
			using UnrealOnboardSettingsPage page = new UnrealOnboardSettingsPage { DataContext = owner };
			ContentControl host = new ContentControl { Content = page };
			Window window = new Window { Width = 1000, Height = 700, Content = host };
			try
			{
				window.Show();
				owner.SidebarSelection = owner.Journeys.Find(previous.Id);
				await SettleAsync();
				owner.SidebarSelection = owner.Journeys.Find(live.Id);
				await SettleAsync();
				AssertDetailVisible();
				int outputIndex = 0;
				foreach (string otherTab in new[] { "Settings", "Tools", "Settings", "Tools" })
				{
					string output = $"Detached output {++outputIndex} on {otherTab}";
					host.Content = new TextBlock { Text = otherTab };
					window.UpdateLayout();
					live.Output.Publish(new OutputLine(output, OutputSource.StdOut));
					host.Content = page;
					await SettleAsync();
					AssertDetailVisible();
					Assert.Contains(output, Text(Assert.IsType<JourneyViewModel>(owner.Journeys.SelectedJourney)));
				}
			}
			finally
			{
				window.Close();
				Avalonia.Application.Current!.Styles.Remove(theme);
			}

			async Task SettleAsync()
			{
				for (int frame = 0; frame < 8; frame++)
				{
					window.UpdateLayout();
					Avalonia.Headless.AvaloniaHeadlessPlatform.ForceRenderTimerTick();
					Dispatcher.UIThread.RunJobs();
					await Task.Delay(50);
				}
			}

			void AssertDetailVisible()
			{
				JourneyDetailView detail = Assert.Single(page.GetVisualDescendants().OfType<JourneyDetailView>());
				Assert.Same(owner.Journeys.SelectedJourney, detail.DataContext);
				Assert.True(detail.Bounds.Width > 0 && detail.Bounds.Height > 0);
				foreach (Avalonia.Visual visual in detail.GetVisualAncestors().Prepend(detail))
				{
					Assert.True(visual.IsVisible && visual.Opacity > 0.99,
						$"{visual.GetType().Name} hides the journey detail: visible={visual.IsVisible}, opacity={visual.Opacity}.");
				}
			}
		}

		[AvaloniaFact]
		public void Sidebar_keeps_all_active_journeys_and_only_five_recent_finished_runs()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey live = MakeJourney("live");
			coordinator.AddActive(live);
			coordinator.AddActive(MakeJourney("queued"));
			coordinator.SetHistory(Enumerable.Range(0, 8).Select(index =>
				new JourneySummary($"past-{index}", "Repeated run", JourneyState.Completed,
					DateTimeOffset.UtcNow.AddDays(-index - 1))).ToArray());
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			Assert.Equal(new[] { "live", "queued", "past-0", "past-1", "past-2", "past-3", "past-4" },
				vm.SidebarItems.Select(row => row.Id));
			Assert.Equal(10, vm.Items.Count);
			int notifications = 0;
			vm.PropertyChanged += (_, args) => notifications += args.PropertyName == nameof(vm.SidebarItems) ? 1 : 0;
			live.MarkStarted(DateTimeOffset.UtcNow);
			coordinator.RaiseStateChanged(live);
			Assert.True(notifications > 0);
		}

		[AvaloniaFact]
		public void History_and_detail_share_the_full_content_width_and_navigation_remains_explicit()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.AddActive(MakeJourney("live"));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			owner.NavigateToJourneysCommand.Execute(null);
			Assert.True(owner.Journeys.IsHistoryVisible);
			Assert.Null(owner.SidebarSelection);
			JourneysView view = new JourneysView { DataContext = owner.Journeys };
			Avalonia.Controls.Window window = new Avalonia.Controls.Window { Width = 640, Height = 480, Content = view };
			try
			{
				window.Show();
				Avalonia.Controls.Border history = view.FindControl<Avalonia.Controls.Border>("HistoryPanel")!;
				Avalonia.Controls.Border detail = view.FindControl<Avalonia.Controls.Border>("DetailPanel")!;
				Assert.True(history.IsVisible);
				Assert.False(detail.IsVisible);
				owner.SidebarSelection = owner.Journeys.Find("live");
				window.UpdateLayout();
				Assert.False(history.IsVisible);
				Assert.True(detail.IsVisible);
				Assert.Equal(view.Bounds.Width, detail.Bounds.Width);
				Assert.True(owner.Journeys.CanOpenSelectedInWindow);
				owner.NavigateToJourneysCommand.Execute(null);
				Assert.True(history.IsVisible);
				Assert.Null(owner.SidebarSelection);
				coordinator.RaiseJourneyAdded(MakeJourney("next"));
				Assert.True(owner.Journeys.IsHistoryVisible);
				owner.SidebarSelection = owner.Journeys.Find("live");
				Assert.False(owner.Journeys.IsHistoryVisible);
				owner.NavigateToCatalogCommand.Execute(null);
				Assert.Null(owner.SidebarSelection);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaFact]
		public async Task Opening_the_view_scans_history_and_builds_summary_rows_without_reading_output()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.SetHistory(
				Summary("j-1", JourneyState.Completed),
				Summary("j-2", JourneyState.Failed));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			vm.MinShimmerMs = 0;

			await vm.OnActivatedAsync();

			Assert.Equal(1, coordinator.RefreshCalls);
			Assert.False(vm.IsLoadingHistory);
			Assert.Equal(2, vm.Items.Count);
			// The list is built purely from journey.json summaries — a summary row holds no journey and no output at all,
			// so listing a journey never reads its output.log however large that log is.
			Assert.All(vm.Items, row => Assert.IsType<JourneySummaryViewModel>(row));
		}

		[AvaloniaFact]
		public void Summary_rows_project_the_history_fields()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			DateTimeOffset created = DateTimeOffset.Now.AddHours(-3);
			coordinator.SetHistory(new JourneySummary("j-x", "Deploy j-x", JourneyState.Failed, created));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;

			coordinator.RaiseHistoryChanged();

			JourneyRowViewModel row = Assert.Single(vm.Items);
			Assert.Equal("j-x", row.Id);
			Assert.Equal("Deploy j-x", row.DisplayName);
			Assert.Equal(JourneyState.Failed, row.State);
			Assert.True(row.IsFailed);
			Assert.True(row.HasTime);
			Assert.Equal("✗", row.Glyph);
		}

		[AvaloniaFact]
		public void A_live_journey_stays_a_full_row_and_its_on_disk_summary_does_not_duplicate_it()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.AddActive(MakeJourney("j-live"));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;

			// History carries the live journey (also on disk) plus a distinct past journey.
			coordinator.SetHistory(
				Summary("j-live", JourneyState.Running),
				Summary("j-past", JourneyState.Completed));
			coordinator.RaiseHistoryChanged();

			Assert.Equal(2, vm.Items.Count);
			JourneyRowViewModel live = Assert.Single(vm.Items, r => r.Id == "j-live");
			JourneyRowViewModel past = Assert.Single(vm.Items, r => r.Id == "j-past");
			Assert.IsType<JourneyViewModel>(live);
			Assert.IsType<JourneySummaryViewModel>(past);
		}

		[AvaloniaFact]
		public void Active_rows_sort_above_historical_and_historical_is_newest_first_with_live_time_sourced()
		{
			DateTimeOffset liveTime = DateTimeOffset.Now;             // newest overall, but a live row still leads
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey live = MakeJourney("j-live");
			live.MarkStarted(liveTime);
			coordinator.AddActive(live);
			coordinator.AddActive(MakeJourney("j-queued"));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;

			DateTimeOffset newer = DateTimeOffset.Now.AddHours(-1);
			DateTimeOffset older = DateTimeOffset.Now.AddHours(-2);
			coordinator.SetHistory(
				new JourneySummary("j-live", "Deploy j-live", JourneyState.Running, liveTime),
				new JourneySummary("h-older", "Deploy h-older", JourneyState.Failed, older),
				new JourneySummary("h-newer", "Deploy h-newer", JourneyState.Completed, newer));
			coordinator.RaiseHistoryChanged();

			// Live/active rows lead (arrival order), then historical summaries newest-first.
			Assert.Equal(new[] { "j-live", "j-queued", "h-newer", "h-older" }, vm.Items.Select(r => r.Id).ToArray());
			Assert.IsType<JourneyViewModel>(vm.Items[0]);
			Assert.IsType<JourneyViewModel>(vm.Items[1]);

			// A running live row's time is the one its own run stamped; a still-queued one has none.
			JourneyRowViewModel liveRow = vm.Items.Single(r => r.Id == "j-live");
			Assert.True(liveRow.HasTime);
			Assert.Equal(liveTime.LocalDateTime.ToString("g"), liveRow.TimeText);
			Assert.False(vm.Items.Single(r => r.Id == "j-queued").HasTime);
		}

		[AvaloniaFact]
		public void A_live_rows_times_come_from_the_journeys_own_stamps_as_its_run_makes_them()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("j-live");
			coordinator.AddActive(journey);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			JourneyViewModel row = Assert.IsType<JourneyViewModel>(Assert.Single(vm.Items));

			// Queued: nothing has stamped a time, so the row shows none rather than a fabricated one.
			Assert.False(row.HasTime);
			Assert.False(row.HasDuration);

			// The run stamps the start time and announces Running; the row takes the time from the journey itself, with no
			// history rescan in the loop.
			DateTimeOffset started = DateTimeOffset.Now.AddMinutes(-2);
			journey.MarkStarted(started);
			journey.TryTransition(JourneyState.Running);
			coordinator.RaiseStateChanged(journey);

			Assert.True(row.HasTime);
			Assert.Equal(started, row.CreatedAt);
			Assert.Equal(started.LocalDateTime.ToString("g"), row.TimeText);
			Assert.False(row.HasDuration);                                         // still running

			// The terminal transition stamps the end time, which completes the duration.
			journey.MarkEnded(started.AddSeconds(75));
			journey.TryTransition(JourneyState.Completed);
			coordinator.RaiseStateChanged(journey);

			Assert.True(row.HasDuration);
			Assert.Equal("1m 15s", row.DurationText);
		}

		[AvaloniaFact]
		public void A_live_rows_time_is_not_displaced_by_the_history_scan()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			DateTimeOffset started = DateTimeOffset.Now.AddMinutes(-5);
			Journey journey = MakeJourney("j-live");
			journey.MarkStarted(started);
			coordinator.AddActive(journey);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;

			// A scan that has not yet seen this journey's record (it is written as the run starts) leaves the row's time
			// alone — the journey's own stamp is the one source, so the two can never disagree.
			coordinator.SetHistory(Summary("h-other", JourneyState.Completed));
			coordinator.RaiseHistoryChanged();

			JourneyRowViewModel row = vm.Items.Single(r => r.Id == "j-live");
			Assert.True(row.HasTime);
			Assert.Equal(started, row.CreatedAt);
		}

		[AvaloniaFact]
		public void A_persisted_terminal_journey_releases_its_live_row()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("j-terminal");
			coordinator.AddActive(journey);
			coordinator.AddActive(MakeJourney("j-queued"));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			Assert.Equal(2, coordinator.StateChangedSubscribers);

			journey.TryTransition(JourneyState.Running);
			journey.TryTransition(JourneyState.Completed);
			coordinator.SetHistory(Summary(journey.Id, JourneyState.Completed));
			coordinator.RaiseHistoryChanged();

			Assert.Equal(new[] { "j-queued", "j-terminal" }, vm.Items.Select(row => row.Id));
			Assert.IsType<JourneySummaryViewModel>(vm.Items[1]);
			Assert.Equal(1, coordinator.StateChangedSubscribers);
		}

		[AvaloniaFact]
		public void A_synchronous_release_is_reconciled_after_the_current_pass()
		{
			DateTimeOffset older = new DateTimeOffset(2026, 7, 23, 10, 0, 0, TimeSpan.Zero);
			DateTimeOffset newer = older.AddHours(1);
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey terminal = MakeJourney("j-terminal");
			coordinator.AddActive(terminal);
			coordinator.AddActive(MakeJourney("j-queued"));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			coordinator.ReleaseWhenOutputBecomesIdle(terminal);

			coordinator.SetHistory(
				new JourneySummary(terminal.Id, terminal.DisplayName, JourneyState.Completed, older),
				new JourneySummary("h-newer", "Deploy h-newer", JourneyState.Completed, newer));
			coordinator.RaiseHistoryChanged();

			Assert.Equal(new[] { "j-queued", "h-newer", "j-terminal" }, vm.Items.Select(row => row.Id));
		}

		[AvaloniaFact]
		public void Cached_terminal_history_is_reconciled_during_construction()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("j-terminal");
			journey.TryTransition(JourneyState.Running);
			journey.TryTransition(JourneyState.Completed);
			coordinator.AddActive(journey);
			coordinator.SetHistory(Summary(journey.Id, JourneyState.Completed));

			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;

			Assert.IsType<JourneySummaryViewModel>(Assert.Single(vm.Items));
			Assert.Equal(0, coordinator.StateChangedSubscribers);
		}

		[AvaloniaFact]
		public void Adding_an_unrelated_journey_preserves_a_retained_terminal_summary_and_its_selection()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey terminal = MakeJourney("retained-terminal");
			terminal.TryTransition(JourneyState.Running);
			terminal.TryTransition(JourneyState.Completed);
			coordinator.AddActive(terminal);
			coordinator.SetHistory(Summary(terminal.Id, JourneyState.Completed));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel view = owner.Journeys;
			JourneySummaryViewModel retained = Assert.IsType<JourneySummaryViewModel>(Assert.Single(view.Items));
			view.SelectedJourney = retained;

			coordinator.RaiseJourneyAdded(MakeJourney("unrelated"));

			Assert.Same(retained, view.SelectedJourney);
			Assert.Same(retained, Assert.Single(view.Items, row => row.Id == terminal.Id));
			Assert.Equal(1, coordinator.StateChangedSubscribers);
		}

		[AvaloniaFact]
		public void A_per_id_history_change_updates_the_summary_row_in_place()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.SetHistory(Summary("j-1", JourneyState.Running));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			coordinator.RaiseHistoryChanged();
			Assert.Equal(JourneyState.Running, Assert.Single(vm.Items).State);

			// The same signal that a per-id RefreshSummary raises keeps the row current — one binding path, no parallel rebuild.
			coordinator.SetHistory(Summary("j-1", JourneyState.Completed));
			coordinator.RaiseHistoryChanged();

			JourneyRowViewModel row = Assert.Single(vm.Items);
			Assert.Equal(JourneyState.Completed, row.State);
			Assert.IsType<JourneySummaryViewModel>(row);
		}

		[AvaloniaFact]
		public void A_journey_dropped_from_history_is_removed_and_selection_falls_back()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.SetHistory(Summary("j-1", JourneyState.Completed), Summary("j-2", JourneyState.Failed));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			coordinator.RaiseHistoryChanged();
			vm.SelectedJourney = vm.Items.Single(r => r.Id == "j-2");

			coordinator.SetHistory(Summary("j-1", JourneyState.Completed));
			coordinator.RaiseHistoryChanged();

			// The removed selection falls back to the remaining row rather than going null while rows exist.
			Assert.Equal("j-1", Assert.Single(vm.Items).Id);
			Assert.Equal("j-1", vm.SelectedJourney?.Id);
		}

		[AvaloniaFact]
		public async Task An_opened_historical_journey_is_removed_when_its_folder_disappears()
		{
			DateTimeOffset created = new DateTimeOffset(2026, 7, 23, 10, 0, 0, TimeSpan.Zero);
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.SetHistory(Summary("j-past", JourneyState.Completed));
			coordinator.SetPastJourney(LoadedPast("j-past", "sample-cine", "Cinematics Trailer", JourneyState.Completed, created, created));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			await vm.PendingOpen!;
			Assert.IsType<JourneyViewModel>(Assert.Single(vm.Items));
			Assert.Equal(1, coordinator.StateChangedSubscribers);

			coordinator.SetHistory();
			coordinator.RaiseHistoryChanged();

			Assert.Empty(vm.Items);
			Assert.Null(vm.SelectedJourney);
			Assert.Equal(0, coordinator.StateChangedSubscribers);
		}

		[AvaloniaFact]
		public void A_replaced_row_keeps_the_selection()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.SetHistory(Summary("j-1", JourneyState.Running));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			coordinator.RaiseHistoryChanged();
			vm.SelectedJourney = vm.Items.Single();

			coordinator.SetHistory(Summary("j-1", JourneyState.Completed));
			coordinator.RaiseHistoryChanged();

			Assert.Equal("j-1", vm.SelectedJourney?.Id);
			Assert.Equal(JourneyState.Completed, vm.SelectedJourney?.State);
			Assert.Same(vm.Items.Single(), vm.SelectedJourney);
		}

		[AvaloniaFact]
		public async Task An_empty_history_leaves_the_list_empty_and_shows_the_empty_state()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			vm.MinShimmerMs = 0;

			await vm.OnActivatedAsync();

			Assert.Empty(vm.Items);
			Assert.False(vm.HasJourneys);
			Assert.True(vm.ShowEmptyState);
			Assert.False(vm.ShowListSkeleton);
		}

		[AvaloniaFact]
		public void A_single_session_journey_renders_as_one_row_not_the_empty_state()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.AddActive(MakeJourney("j-live"));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;

			// One session journey => a single full row, the populated list/detail state (not empty, not shimmering).
			Assert.IsType<JourneyViewModel>(Assert.Single(vm.Items));
			Assert.True(vm.HasJourneys);
			Assert.False(vm.ShowEmptyState);
			Assert.False(vm.ShowListSkeleton);
		}

		[AvaloniaFact]
		public void Setting_IsLoadingHistory_raises_its_dependents()
		{
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(new FakeJourneysCoordinator());
			JourneysViewModel vm = owner.Journeys;

			List<string?> changed = new List<string?>();
			vm.PropertyChanged += (_, e) => changed.Add(e.PropertyName);

			vm.IsLoadingHistory = true;

			Assert.Contains(nameof(JourneysViewModel.ShowListSkeleton), changed);
			Assert.Contains(nameof(JourneysViewModel.ShowEmptyState), changed);
			// Shimmer shows while scanning an otherwise-empty list; it never hides existing content.
			Assert.True(vm.ShowListSkeleton);
			Assert.False(vm.ShowEmptyState);
		}

		[AvaloniaFact]
		public void A_newly_added_live_journey_appears_as_a_full_row()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;

			coordinator.RaiseJourneyAdded(MakeJourney("j-new"));

			JourneyRowViewModel row = Assert.Single(vm.Items);
			Assert.IsType<JourneyViewModel>(row);
			Assert.Equal("j-new", row.Id);
			Assert.Same(row, vm.SelectedJourney);
			Assert.True(vm.CanOpenSelectedInWindow);
		}

		[AvaloniaFact]
		public async Task Selecting_a_summary_loads_it_into_a_full_detail_row()
		{
			DateTimeOffset created = new DateTimeOffset(2026, 7, 23, 10, 0, 0, TimeSpan.Zero);
			DateTimeOffset ended = created.AddSeconds(75);
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.SetHistory(Summary("j-past", JourneyState.Completed));
			coordinator.SetPastJourney(LoadedPast("j-past", "sample-cine", "Cinematics Trailer", JourneyState.Completed, created, ended, Written("hello from deploy")));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			coordinator.RaiseHistoryChanged();

			// A freshly-listed past journey is a lightweight summary row and cannot open in a window yet.
			Assert.IsType<JourneySummaryViewModel>(vm.SelectedJourney);
			Assert.False(vm.CanOpenSelectedInWindow);

			// Opening it (selection) loads it on demand: the row upgrades in place to a full JourneyViewModel driving
			// the same detail view — package label + avatar, status, times, and output all off the loaded Journey.
			await vm.PendingOpen!;

			JourneyViewModel full = Assert.IsType<JourneyViewModel>(vm.SelectedJourney);
			Assert.Equal("j-past", full.Id);
			Assert.Equal("Cinematics Trailer", full.Title);                       // the package's own label
			Assert.Equal(PackageAvatar.For("sample-cine").Initials, full.Initials);
			Assert.Equal(PackageAvatar.For("sample-cine").PaletteIndex, full.AvatarPaletteIndex);
			Assert.Equal(JourneyState.Completed, full.State);
			Assert.Equal(created, full.CreatedAt);
			Assert.True(full.HasDuration);
			Assert.Equal("1m 15s", full.DurationText);
			Assert.False(full.CanCancel);                                          // terminal, not cancellable
			// Its output is the journey's own, seeded from output.log when it was loaded — the same subscription a live
			// row makes, with nothing running behind it to add to it.
			Assert.Null(full.Journey.Execution);
			RawOutputLineViewModel line = Assert.IsType<RawOutputLineViewModel>(Assert.Single(full.Lines));
			Assert.Equal("hello from deploy", line.Text);
			Assert.True(vm.CanOpenSelectedInWindow);
			Assert.Same(full, Assert.Single(vm.Items));
		}

		[AvaloniaFact]
		public async Task A_reconstructed_historical_row_stays_below_live_rows_and_in_history_order()
		{
			DateTimeOffset older = new DateTimeOffset(2026, 7, 23, 10, 0, 0, TimeSpan.Zero);
			DateTimeOffset newer = older.AddHours(1);
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.SetHistory(new JourneySummary("h-older", "Deploy h-older", JourneyState.Completed, older));
			coordinator.SetPastJourney(LoadedPast("h-older", "older-package", null, JourneyState.Completed, older, older));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;

			await vm.PendingOpen!;
			Assert.IsType<JourneyViewModel>(Assert.Single(vm.Items));

			coordinator.RaiseJourneyAdded(MakeJourney("j-live"));
			coordinator.SetHistory(
				new JourneySummary("h-older", "Deploy h-older", JourneyState.Completed, older),
				new JourneySummary("h-newer", "Deploy h-newer", JourneyState.Failed, newer));
			coordinator.RaiseHistoryChanged();

			Assert.Equal(new[] { "j-live", "h-newer", "h-older" }, vm.Items.Select(row => row.Id));
		}

		[AvaloniaFact]
		public async Task Selecting_a_summary_without_a_label_falls_back_to_the_identifier()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.SetHistory(Summary("j-nolabel", JourneyState.Completed));
			coordinator.SetPastJourney(LoadedPast("j-nolabel", "sample-cine", label: null, JourneyState.Completed, DateTimeOffset.Now, DateTimeOffset.Now));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			coordinator.RaiseHistoryChanged();

			await vm.PendingOpen!;

			JourneyViewModel full = Assert.IsType<JourneyViewModel>(vm.SelectedJourney);
			Assert.Equal("sample-cine", full.Title);                            // no label -> identifier fallback
		}

		[AvaloniaFact]
		public async Task A_failed_load_surfaces_an_error_without_crashing()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.SetHistory(Summary("j-corrupt", JourneyState.Completed));
			// No SetPastJourney: LoadPastJourney returns null (record/package data missing/corrupt).
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			coordinator.RaiseHistoryChanged();

			await vm.PendingOpen!;

			// The row stays a summary (no upgrade) and shows a clear error rather than crashing.
			JourneySummaryViewModel summary = Assert.IsType<JourneySummaryViewModel>(vm.SelectedJourney);
			Assert.True(summary.HasReconstructionError);
			Assert.False(vm.CanOpenSelectedInWindow);
			Assert.True(coordinator.LoadPastCalls > 0);
		}

		[AvaloniaFact]
		public async Task Cloning_for_a_window_rebuilds_independent_vms_for_live_and_past()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.SetHistory(Summary("j-past", JourneyState.Completed));
			coordinator.SetPastJourney(LoadedPast("j-past", "sample-cine", "Cinematics Trailer", JourneyState.Completed, DateTimeOffset.Now, DateTimeOffset.Now, Written("hello from deploy")));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			coordinator.RaiseHistoryChanged();
			await vm.PendingOpen!;

			// Past: the window clone is an independent VM over the same loaded Journey — same identity + output, and it
			// stays terminal with no execution behind it, so it is not cancellable.
			JourneyViewModel past = Assert.IsType<JourneyViewModel>(vm.SelectedJourney);
			JourneyViewModel pastClone = past.CloneForWindow();
			Assert.NotSame(past, pastClone);
			Assert.Same(past.Journey, pastClone.Journey);
			Assert.Null(pastClone.Journey.Execution);
			Assert.False(pastClone.CanCancel);
			Assert.Equal("j-past", pastClone.Id);
			Assert.Equal("Cinematics Trailer", pastClone.Title);
			Assert.Equal("hello from deploy", Assert.IsType<RawOutputLineViewModel>(Assert.Single(pastClone.Lines)).Text);

			// Live: the window clone rewraps the in-memory Journey unchanged.
			JourneyViewModel live = new JourneyViewModel(coordinator, MakeJourney("j-live"));
			JourneyViewModel liveClone = live.CloneForWindow();
			Assert.NotSame(live, liveClone);
			Assert.Same(live.Journey, liveClone.Journey);
		}

		[AvaloniaFact]
		public void A_live_row_shows_the_output_so_far_then_the_lines_published_after_it()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("j-live");
			journey.Output.Publish(new OutputLine("already written", OutputSource.StdOut));
			Dispatcher.UIThread.RunJobs();
			coordinator.AddActive(journey);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;

			// Subscribing takes the journey's output as it stands, so a row built mid-run starts with the run's output.
			JourneyViewModel row = Assert.IsType<JourneyViewModel>(Assert.Single(vm.Items));
			Assert.Equal(new[] { "already written" }, Text(row));

			journey.Output.Publish(new OutputLine("streamed", OutputSource.StdOut));
			Dispatcher.UIThread.RunJobs();

			// The tail carries the lines published after that — each once, in order.
			Assert.Equal(new[] { "already written", "streamed" }, Text(row));
		}

		[AvaloniaFact]
		public void A_live_window_clone_built_on_a_worker_drains_all_output_on_the_ui_thread()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("j-live");
			journey.Output.Publish(new OutputLine("already written", OutputSource.StdOut));
			JourneyViewModel source = new JourneyViewModel(coordinator, journey);
			JourneyViewModel? clone = null;
			List<bool> mutationThreads = new List<bool>();

			Dispatcher.UIThread.Invoke(() =>
			{
				Thread worker = new Thread(() =>
				{
					clone = source.CloneForWindow();
					journey.Output.Publish(new OutputLine("published while the UI thread is blocked", OutputSource.StdOut));
				});
				worker.Start();
				Assert.True(worker.Join(TimeSpan.FromSeconds(5)));

				// The clone is not bound until it returns to the UI thread, so its worker must only capture the latest snapshot.
				Assert.Empty(clone!.Lines);
				clone.Lines.CollectionChanged += (_, _) => mutationThreads.Add(Dispatcher.UIThread.CheckAccess());
			});

			Dispatcher.UIThread.RunJobs();

			Assert.Equal(new[] { "already written", "published while the UI thread is blocked" }, Text(clone!));
			Assert.All(mutationThreads, Assert.True);
			clone!.Dispose();
			source.Dispose();
		}

		[AvaloniaFact]
		public void A_window_clone_of_a_live_row_takes_the_output_and_the_tail_without_duplicating_a_line()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("j-live");
			journey.Output.Publish(new OutputLine("already written", OutputSource.StdOut));
			Dispatcher.UIThread.RunJobs();
			coordinator.AddActive(journey);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			JourneyViewModel row = Assert.IsType<JourneyViewModel>(Assert.Single(vm.Items));
			journey.Output.Publish(new OutputLine("streamed", OutputSource.StdOut));
			Dispatcher.UIThread.RunJobs();

			// The window clone subscribes to the same journey in its own right: it takes the output as it now stands
			// rather than replaying it on top of the list row's copy.
			JourneyViewModel clone = row.CloneForWindow();
			Assert.Equal(new[] { "already written", "streamed" }, Text(clone));

			journey.Output.Publish(new OutputLine("after the clone", OutputSource.StdOut));
			Dispatcher.UIThread.RunJobs();

			// Both rows read the same journey, each holding every line exactly once.
			string[] expected = new[] { "already written", "streamed", "after the clone" };
			Assert.Equal(expected, Text(row));
			Assert.Equal(expected, Text(clone));

			// The disposed clone lets go of the journey; the row it was cloned from keeps reading.
			clone.Dispose();
			journey.Output.Publish(new OutputLine("after the clone closed", OutputSource.StdOut));
			Dispatcher.UIThread.RunJobs();
			Assert.Equal(expected, Text(clone));
			Assert.Equal(expected.Append("after the clone closed"), Text(row));
		}

		[AvaloniaFact]
		public void A_queued_rows_output_starts_when_the_run_it_is_waiting_for_begins()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("j-queued");
			coordinator.AddActive(journey);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			JourneyViewModel row = Assert.IsType<JourneyViewModel>(Assert.Single(vm.Items));

			// Queued: nothing has run it, so its output is empty — but the row is already reading it, with no attach step
			// left to make when the run starts.
			Assert.Empty(row.Lines);

			// The journey is given its run, which publishes before the row hears about the transition.
			journey.AttachExecution(new StubExecution());
			journey.Output.Publish(new OutputLine("provisioning", OutputSource.StdOut));
			Dispatcher.UIThread.RunJobs();
			journey.TryTransition(JourneyState.Running);
			coordinator.RaiseStateChanged(journey);
			journey.Output.Publish(new OutputLine("deploying", OutputSource.StdOut));
			Dispatcher.UIThread.RunJobs();

			Assert.Equal(new[] { "provisioning", "deploying" }, Text(row));
		}

		[AvaloniaFact]
		public void Cancellability_follows_the_journey_through_its_run()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("j-live");
			coordinator.AddActive(journey);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			JourneyViewModel row = Assert.IsType<JourneyViewModel>(Assert.Single(vm.Items));

			// Queued: nothing is running it yet, and cancelling a queued journey drops it from the queue (REQ-F-16).
			Assert.Equal(JourneyState.Queued, row.State);
			Assert.Null(journey.Execution);
			Assert.True(row.CanCancel);

			journey.TryTransition(JourneyState.Running);
			coordinator.RaiseStateChanged(journey);
			Assert.True(row.CanCancel);

			journey.TryTransition(JourneyState.Completed);
			coordinator.RaiseStateChanged(journey);
			Assert.False(row.CanCancel);
		}

		[AvaloniaFact]
		public void Disposing_the_view_model_releases_each_live_row_subscription()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("j-live");
			coordinator.AddActive(journey);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			JourneyViewModel row = Assert.IsType<JourneyViewModel>(Assert.Single(vm.Items));
			Assert.Equal(1, coordinator.StateChangedSubscribers);

			vm.Dispose();

			Assert.Equal(0, coordinator.StateChangedSubscribers);

			// The released row is inert: a late state change or line reaches no handler.
			coordinator.RaiseStateChanged(journey);
			journey.Output.Publish(new OutputLine("late", OutputSource.StdOut));
			Assert.Empty(row.Lines);
		}

		[AvaloniaFact]
		public void A_journey_add_callback_captured_before_disposal_is_ignored_after_disposal()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			Action<Journey>? callback = coordinator.CaptureJourneyAdded();
			Assert.NotNull(callback);

			vm.Dispose();
			callback(MakeJourney("j-late"));
			Dispatcher.UIThread.RunJobs();

			Assert.Empty(vm.Items);
			Assert.Equal(0, coordinator.StateChangedSubscribers);
		}

		[AvaloniaFact]
		public void A_reconstructed_row_already_posted_to_the_dispatcher_is_released_after_disposal()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			coordinator.SetHistory(Summary("j-past", JourneyState.Completed));
			coordinator.SetPastJourney(LoadedPast("j-past", "sample-cine", "Cinematics Trailer", JourneyState.Completed, DateTimeOffset.Now, DateTimeOffset.Now));
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;

			coordinator.RaiseHistoryChanged();
			Assert.True(SpinWait.SpinUntil(() => coordinator.StateChangedSubscribers == 1, TimeSpan.FromSeconds(5)));
			vm.Dispose();
			Dispatcher.UIThread.RunJobs();

			Assert.IsType<JourneySummaryViewModel>(Assert.Single(vm.Items));
			Assert.Equal(0, coordinator.StateChangedSubscribers);
		}

		[AvaloniaFact]
		public void A_live_rows_posted_updates_are_inert_after_disposal()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			Journey journey = MakeJourney("j-live");
			coordinator.AddActive(journey);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			JourneyViewModel row = Assert.IsType<JourneyViewModel>(Assert.Single(vm.Items));
			List<string?> changed = new List<string?>();
			row.PropertyChanged += (_, e) => changed.Add(e.PropertyName);

			Dispatcher.UIThread.Invoke(() =>
			{
				Thread worker = new Thread(() =>
				{
					journey.Output.Publish(new OutputLine("late", OutputSource.StdOut));
					journey.TryTransition(JourneyState.Running);
					coordinator.RaiseStateChanged(journey);
				});
				worker.Start();
				Assert.True(worker.Join(TimeSpan.FromSeconds(5)));
				vm.Dispose();
			});
			Dispatcher.UIThread.RunJobs();

			Assert.Empty(row.Lines);
			Assert.Empty(changed);
		}

		[AvaloniaFact]
		public async Task Only_the_latest_activation_clears_the_shimmer()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator { GateScans = true };
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			vm.MinShimmerMs = 0;

			Task first = vm.OnActivatedAsync();
			Task second = vm.OnActivatedAsync();
			Assert.True(vm.IsLoadingHistory);

			coordinator.CompleteScan(0);
			await first;
			// The superseded activation must not clear the shimmer while the latest scan is still pending.
			Assert.True(vm.IsLoadingHistory);

			coordinator.CompleteScan(1);
			await second;
			Assert.False(vm.IsLoadingHistory);
		}

		[AvaloniaFact]
		public async Task A_scan_fault_is_observed_and_still_clears_the_shimmer()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator { FailScan = true };
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator);
			JourneysViewModel vm = owner.Journeys;
			vm.MinShimmerMs = 0;

			await vm.OnActivatedAsync();

			Assert.False(vm.IsLoadingHistory);
			Assert.Equal(1, coordinator.RefreshCalls);
		}

		[AvaloniaFact]
		public void Opening_the_Journeys_surface_triggers_the_scan()
		{
			FakeJourneysCoordinator coordinator = new FakeJourneysCoordinator();
			UnrealOnboardViewModel vm = new UnrealOnboardViewModel(coordinator);
			vm.Journeys.MinShimmerMs = 0;

			// 1 = the Journeys surface; selecting it kicks off the on-disk scan (deferred off startup).
			vm.SurfaceIndex = 1;

			Assert.Equal(1, coordinator.RefreshCalls);
		}

		// --- Harness ---------------------------------------------------------------------------------------------------

		static string[] Text(JourneyViewModel row)
			=> row.Lines.Select(line => Assert.IsType<RawOutputLineViewModel>(line).Text).ToArray();

		// The lines a past journey's output.log held, as the coordinator read them back for it.
		static OutputLine[] Written(params string[] lines)
			=> lines.Select(text => new OutputLine(text, OutputSource.StdOut)).ToArray();

		static JourneySummary Summary(string id, JourneyState status)
			=> new JourneySummary(id, "Deploy " + id, status, DateTimeOffset.Now);

		// A past journey as the coordinator loads it: the record read back from journey.json paired with a genuine
		// BoardingPass re-parsed from travel-package.json (label parsed from the source, or null) and the output read
		// from its output.log — no legs, no execution.
		static Journey LoadedPast(string id, string identifier, string? label, JourneyState status, DateTimeOffset createdAt, DateTimeOffset? endedAt, params OutputLine[] output)
		{
			BoardingPass pass = new BoardingPass(identifier, "{\"version\":\"v0.02\"}", "//Project/Main") { Label = label };
			JourneyRecord record = new JourneyRecord
			{
				Id = id,
				DisplayName = identifier,
				PackageIdentifier = identifier,
				CreatedAt = createdAt,
				EndedAt = endedAt,
				Status = status,
				FlightPlan = new Dictionary<string, JsonNode>(),
			};
			return Journey.FromRecord(record, pass, Array.Empty<ResolvedLeg>(), output);
		}

		static Journey MakeJourney(string id)
		{
			BoardingPass pass = new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main");
			ResolvedLeg leg = new ResolvedLeg(new DeclaredLeg("deploy", "deploy", Array.Empty<string>(), null), new UnrunLeg());
			return new Journey(id, "Deploy " + id, pass, new FlightPlanContext(), new[] { leg });
		}

		/// <summary>
		/// A leg no test here ever runs: these rows project a journey's identity, state and output, so the journey needs a
		/// leg to exist at all but never one that executes.
		/// </summary>
		sealed class UnrunLeg : ObservableObject, ILeg
		{
			public bool IsValid => true;

			public void SeedContext(IFlightPlanContext context)
			{
			}

			public Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
				=> throw new NotSupportedException();
		}

		/// <summary>The run behind a live journey, which these tests only need to exist: the output it would publish is
		/// published straight into the journey's own store instead.</summary>
		sealed class StubExecution : IJourneyExecution
		{
			public Task RunAsync(CancellationToken ct) => Task.CompletedTask;
			public void Cancel() { }
		}

		/// <summary>
		/// Coordinator fake for the journeys list: a settable <c>History</c> + raiseable <c>HistoryChanged</c>/
		/// <c>JourneyAdded</c>/<c>StateChanged</c>, subscriber counts, and optional scan gating / faulting. Every other
		/// surface mirrors the inert <see cref="NullUnrealOnboardCoordinator"/>.
		/// </summary>
		sealed class FakeJourneysCoordinator : IUnrealOnboardCoordinator
		{
			readonly List<Journey> _active = new List<Journey>();
			readonly List<TaskCompletionSource> _gates = new List<TaskCompletionSource>();
			readonly Dictionary<string, Journey> _pastJourneys = new Dictionary<string, Journey>(StringComparer.OrdinalIgnoreCase);
			IReadOnlyList<JourneySummary> _history = Array.Empty<JourneySummary>();

			public int RefreshCalls { get; private set; }
			public int LoadPastCalls { get; private set; }
			public bool GateScans { get; set; }
			public bool FailScan { get; set; }

			/// <summary>The Journey returned for an id on open, its output already seeded from that journey's log.</summary>
			public void SetPastJourney(Journey past) => _pastJourneys[past.Id] = past;

			public int StateChangedSubscribers => StateChanged?.GetInvocationList().Length ?? 0;

			public void SetHistory(params JourneySummary[] summaries) => _history = summaries;
			public void AddActive(Journey journey) => _active.Add(journey);
			public Action<Journey>? CaptureJourneyAdded() => JourneyAdded;
			public void RaiseHistoryChanged() => HistoryChanged?.Invoke();
			public void RaiseStateChanged(Journey journey) => StateChanged?.Invoke(journey);
			public void CompleteScan(int index) => _gates[index].SetResult();
			public void ReleaseWhenOutputBecomesIdle(Journey journey) => journey.Output.WhenIdleInline(() =>
			{
				_active.Remove(journey);
				HistoryChanged?.Invoke();
			});

			public void RaiseJourneyAdded(Journey journey)
			{
				_active.Add(journey);
				JourneyAdded?.Invoke(journey);
			}

			public IReadOnlyList<Journey> Active => _active;
			public event Action<Journey>? StateChanged;
			public event Action? CatalogChanged { add { } remove { } }
			public event Action<Journey>? JourneyAdded;
			public Task<OnboardInputDescription> DescribeInputsAsync(string identifier, CancellationToken ct) => throw new NotSupportedException();
			public Task<OnboardInputDescription> DescribeInputsAsync(OnboardInputDraft draft, CancellationToken ct) => throw new NotSupportedException();
			public Task<OnboardPreparationResult> PrepareAsync(OnboardInputDraft draft, CancellationToken ct) => throw new NotSupportedException();
			public Journey Accept(PreparedOnboardOperation prepared, CancellationToken ct) => throw new NotSupportedException();
			public OnboardInputDraft CreateRetryDraft(Journey journey) => throw new NotSupportedException();
			public Task<JourneyResult> WaitForCompletionAsync(string journeyId, CancellationToken ct) => throw new NotSupportedException();
			public Task<JourneyResult> CancelAsync(string journeyId, CancellationToken ct) => throw new NotSupportedException();
			public Task StopAsync() => Task.CompletedTask;

			public EpicGames.Core.DirectoryReference GetJourneyDirectory(string journeyId) => throw new NotSupportedException();
			public EpicGames.Core.DirectoryReference GetJourneysRootDirectory() => throw new NotSupportedException();

			public IReadOnlyList<JourneySummary> History => _history;
			public event Action? HistoryChanged;

			public Journey? LoadPastJourney(string journeyId)
			{
				LoadPastCalls++;
				return _pastJourneys.GetValueOrDefault(journeyId);
			}

			public Task RefreshHistoryAsync(CancellationToken ct)
			{
				RefreshCalls++;
				if (FailScan)
				{
					throw new InvalidOperationException("scan failed");
				}
				if (GateScans)
				{
					TaskCompletionSource gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
					_gates.Add(gate);
					return gate.Task;
				}
				HistoryChanged?.Invoke();
				return Task.CompletedTask;
			}

			public IReadOnlyCollection<string> Favorites => Array.Empty<string>();
			public void SaveFavorites(IEnumerable<string> identifiers) { }
			public bool DiscoverFeaturedExpanded { get; set; } = true;
			public bool DiscoverFavoritesExpanded { get; set; } = true;

			public string DeployToolId { get; set; } = "deploy-tool-windows";
			public string? DeployToolPinnedDeploymentId { get; set; }
			public Task<IReadOnlyList<CachedTool>> ListCachedToolsAsync(CancellationToken ct) => Task.FromResult<IReadOnlyList<CachedTool>>(Array.Empty<CachedTool>());
			public Task DeleteCachedToolAsync(string toolId, string deploymentId, CancellationToken ct) => Task.CompletedTask;

			public async IAsyncEnumerable<CatalogEntry> GetCatalogAsync([EnumeratorCancellation] CancellationToken ct)
			{
				await Task.CompletedTask;
				yield break;
			}

			public Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct) => Task.FromResult<HydratedCard?>(null);
			public Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct) => Task.FromResult<byte[]?>(null);
			public Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct) => throw new PackageNotFoundException(identifier);
			public CatalogEntry? IngestFile(string filePath) => null;
			public IReadOnlyList<CatalogEntry> AddedFilePasses => Array.Empty<CatalogEntry>();
			public void RemoveFile(string identifier) { }
			public void RefreshCatalog() { }

			public void Enqueue(Journey journey) { }
			public void Cancel(string journeyId) { }
		}
	}
}
