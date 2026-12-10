// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json.Nodes;
using System.Threading;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Layout;
using Avalonia.Threading;
using Avalonia.VisualTree;
using FluentAvalonia.Styling;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class JourneyBarstackTests
	{
		// FORT-1155365 attachment 4776125, copied unchanged.
		const string RealRun = """
			{"step_list": 0, "msg": "Create or update perforce workspace, setup UGS filtering"}
			{"step_list": 1, "msg": "Flushing: CleanSync *must* complete before using workspace [workspace]"}
			{"step_list": 2, "msg": "Fetch desired state with content hashes, prepare for clean"}
			{"step_list": 3, "msg": "CleanSync: Retain existing, harvest local files, sync from p4"}
			{"step_barstack": 0, "name": "Dirs", "categories": ["Completed", "Remaining", "Removed"], "list_idx": 3, "msg": "step_barstack"}
			{"step_barstack": 1, "name": "Files", "categories": ["Retained", "Harvested", "PreFetched", "LineEnd-Fix", "Storage", "Perforce", "Remaining", "Removed"], "list_idx": 3, "msg": "step_barstack"}
			{"step_barstack": 2, "name": "Bytes", "categories": ["Retained", "Harvested", "PreFetched", "LineEnd-Fix", "Storage", "Perforce", "Remaining", "Removed"], "list_idx": 3, "msg": "step_barstack"}
			{"step_list": 4, "msg": "Disk Space: CleanSync will pause if less than 32.00 GBytes free"}
			{"step_barstack": 4, "name": "Bytes", "categories": ["Used", "Workspace", "Needed", "Free", "Removed"], "list_idx": 4, "msg": "step_barstack"}
			{"step_list": 5, "msg": "Match UGS sync with completed CleanSync (ok to fail)"}
			{"step_list": 6, "msg": "Restart UGS GUI, check for updates"}
			{"step_list": 7, "msg": "Onboard tasks complete"}
			{"bar": 2, "step": 0, "msg": "Create or update perforce workspace, setup UGS filtering"}
			{"barstack": 4, "name": "Bytes", "values": [1146067259392, 0, 0, 1052888887296, 0], "msg": "barstack"}
			{"label_barstack": 4, "name": "Bytes", "label": "[workspace] 2.00 TBytes", "value": 2198956146688, "msg": "label_barstack"}
			{"bar": 15, "step": 1, "msg": "Flushing: CleanSync *must* complete before using workspace [workspace]"}
			{"bar": 17, "step": 2, "msg": "Fetch desired state with content hashes, prepare for clean"}
			{"label_barstack": 1, "name": "Files", "label": "5,106,570 Files", "value": 5106570, "msg": "label_barstack"}
			{"label_barstack": 0, "name": "Dirs", "label": "3,070,429 Dirs", "value": 3070429, "msg": "label_barstack"}
			{"label_barstack": 2, "name": "Bytes", "label": "814.52 GBytes", "value": 874583444747, "msg": "label_barstack"}
			{"bar": 41, "step": 3, "msg": "CleanSync: Retain existing, harvest local files, sync from p4"}
			{"barstack": 0, "name": "Dirs", "values": [0, 3070429, 0], "msg": "barstack"}
			{"barstack": 1, "name": "Files", "values": [0, 0, 0, 0, 0, 0, 5106570, 0], "msg": "barstack"}
			{"barstack": 2, "name": "Bytes", "values": [0, 0, 0, 0, 0, 0, 874583444747, 0], "msg": "barstack"}
			{"barstack": 0, "name": "Dirs", "values": [3070429, 0, 3984], "msg": "barstack"}
			{"barstack": 1, "name": "Files", "values": [5105722, 0, 0, 0, 0, 848, 0, 0], "msg": "barstack"}
			{"barstack": 2, "name": "Bytes", "values": [873501202258, 0, 0, 0, 0, 1082242489, 0, 0], "msg": "barstack"}
			{"barstack": 4, "name": "Bytes", "values": [269607547637, 874583444747, 0, 1054765154304, 0], "msg": "barstack"}
			{"bar": 80, "step": 4, "msg": "Disk Space: CleanSync will pause if less than 32.00 GBytes free"}
			{"bar": 80, "step": 5, "msg": "Match UGS sync with completed CleanSync (ok to fail)"}
			{"step_failed": 5, "msg": "non fatal error, skipping: Match UGS sync with completed CleanSync (ok to fail)"}
			{"bar": 99, "step": 6, "msg": "Restart UGS GUI, check for updates"}
			{"bar": 100, "step": 7, "msg": "Onboard tasks complete"}
			""";

		static OutputLine[] Fixture() => RealRun.Split('\n').Select(text => new OutputLine(text.TrimEnd('\r'), OutputSource.StdOut)).ToArray();
		static BoardingPass Pass() => new BoardingPass("barstack-fixture", "{\"version\":\"v0.02\"}", "//Fixture/Main");
		static Journey Live() => new Journey("barstack-live", "Barstack fixture", Pass(), new FlightPlanContext(), Array.Empty<ResolvedLeg>());
		static void Publish(Journey journey, IEnumerable<OutputLine> lines)
		{
			foreach (OutputLine line in lines)
			{
				journey.Output.Publish(line);
			}
			// Output flushes are always posted, so UI-thread callers drain them here. Worker-thread callers drain explicitly.
			if (Dispatcher.UIThread.CheckAccess())
			{
				Dispatcher.UIThread.RunJobs();
			}
		}

		[AvaloniaFact]
		public void First_updates_keep_sparse_ids_phase_ownership_labels_and_remaining_work()
		{
			Journey journey = Live();
			using JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
			Thread worker = new Thread(() => Publish(journey, Fixture().Take(24)));
			worker.Start();
			Assert.True(worker.Join(TimeSpan.FromSeconds(5)));
			Assert.Empty(row.Phases);
			Dispatcher.UIThread.RunJobs();
			Assert.Equal(new[] { 0, 1, 2 }, row.Phases.Single(phase => phase.Id == 3).Barstacks.Select(bar => bar.Id));
			JourneyBarstackViewModel disk = Assert.Single(row.Phases.Single(phase => phase.Id == 4).Barstacks);
			Assert.Equal(4, disk.Id);
			Assert.True(disk.IsDiskSpace);
			Assert.Equal("", disk.CompletionText);
			Assert.Equal("[workspace] 2.00 TBytes", disk.Label);
			Assert.Equal(2198956146688, disk.Total);
			Assert.Equal(new double[] { 1146067259392, 0, 0, 1052888887296 }, disk.Segments.Select(segment => segment.Value));
			IReadOnlyList<JourneyBarstackViewModel> sync = row.Phases.Single(phase => phase.Id == 3).Barstacks;
			Assert.Equal(new[] { "3,070,429 Dirs", "5,106,570 Files", "814.52 GBytes" }, sync.Select(bar => bar.Label));
			Assert.Equal(new double[] { 3070429, 5106570, 874583444747 }, sync.Select(bar => bar.Total));
			Assert.All(sync, bar =>
			{
				Assert.False(bar.IsDiskSpace);
				Assert.Equal(0, bar.CompletedFraction);
				Assert.Equal(bar.Total, bar.Segments.Single(segment => segment.Label == "Remaining").Value);
			});
			Assert.Equal(new[] { "Retained", "Harvested", "PreFetched", "LineEnd-Fix", "Storage", "Perforce", "Remaining" }, sync[1].Segments.Select(segment => segment.Label));
			Assert.Equal(41, row.OverallProgress);
		}

		[AvaloniaFact]
		public void Final_updates_match_historical_replay_without_changing_raw_output_or_failure_state()
		{
			Journey journey = Live();
			using JourneyViewModel live = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
			Publish(journey, Fixture());
			Journey past = Journey.FromRecord(new JourneyRecord
			{
				Id = "barstack-past",
				DisplayName = "Barstack fixture",
				PackageIdentifier = "barstack-fixture",
				Status = JourneyState.Completed,
				CreatedAt = new DateTimeOffset(2026, 9, 17, 22, 0, 0, TimeSpan.Zero),
				FlightPlan = new Dictionary<string, JsonNode>(),
			}, Pass(), Array.Empty<ResolvedLeg>(), Fixture());
			using JourneyViewModel history = new JourneyViewModel(new NullUnrealOnboardCoordinator(), past, isHistorical: true);
			foreach (JourneyViewModel row in new[] { live, history })
			{
				JourneyBarstackViewModel[] bars = row.Phases.SelectMany(phase => phase.Barstacks).ToArray();
				Assert.Equal(new[] { 0, 1, 2, 4 }, bars.Select(bar => bar.Id));
				Assert.Equal(new double[] { 3070429, 0 }, bars[0].Segments.Select(segment => segment.Value));
				Assert.Equal(new double[] { 5105722, 0, 0, 0, 0, 848, 0 }, bars[1].Segments.Select(segment => segment.Value));
				Assert.Equal(new double[] { 873501202258, 0, 0, 0, 0, 1082242489, 0 }, bars[2].Segments.Select(segment => segment.Value));
				Assert.Equal(new double[] { 269607547637, 874583444747, 0, 1054765154304 }, bars[3].Segments.Select(segment => segment.Value));
				Assert.Equal(new double[] { 3070429, 5106570, 874583444747, 2198956146688 }, bars.Select(bar => bar.Total));
				Assert.All(bars.Take(3), bar => Assert.Equal(1, bar.CompletedFraction));
				Assert.True(row.Phases.Single(phase => phase.Id == 5).IsFailed);
				Assert.Equal(Fixture().Select(line => line.Text), row.Lines.Cast<RawOutputLineViewModel>().Select(line => line.Text));
			}
		}

		[AvaloniaFact]
		public void Bar_only_records_refresh_the_phase_and_repeated_updates_do_not_duplicate_bars()
		{
			Journey journey = Live();
			using JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
			Publish(journey, Lines(
				"{\"step_barstack\":42,\"name\":\"Files\",\"categories\":[\"Retained\",\"Remaining\"],\"list_idx\":8}",
				"{\"step_list\":20,\"msg\":\"Unrelated\"}",
				"{\"step_list\":8,\"msg\":\"Owner defined later\"}",
				"{\"barstack\":42,\"name\":\"Files\",\"values\":[25,75]}"));
			IReadOnlyList<JourneyPhaseViewModel> phases = row.Phases;
			Publish(journey, Lines(
				"{\"barstack\":42,\"name\":\"Files\",\"values\":[70,30]}",
				"{\"label_barstack\":42,\"name\":\"Files\",\"label\":\"New label\",\"value\":100}",
				"{\"step_barstack\":42,\"name\":\"Bytes\",\"categories\":[\"Used\"],\"list_idx\":20}",
				"{\"barstack\":42,\"name\":\"Files\",\"values\":[70,30]}"));
			Assert.NotSame(phases, row.Phases);
			Assert.Empty(row.Phases.Single(phase => phase.Id == 20).Barstacks);
			JourneyBarstackViewModel bar = Assert.Single(row.Phases.Single(phase => phase.Id == 8).Barstacks);
			Assert.Equal("New label", bar.Label);
			Assert.Equal(0.7, bar.CompletedFraction);
			Assert.Equal(new double[] { 70, 30 }, bar.Segments.Select(segment => segment.Value));
			phases = row.Phases;
			Publish(journey, Lines("ordinary raw output"));
			Assert.Same(phases, row.Phases);
		}

		[Fact]
		public void Removed_is_excluded_and_zero_totals_have_no_invalid_percentages()
		{
			JourneyBarstackViewModel zero = Reduce("{\"barstack\":4,\"name\":\"Files\",\"values\":[0,0,900]}");
			Assert.Equal(0, zero.Total);
			Assert.False(zero.HasValues);
			Assert.Equal(0, zero.CompletedFraction);
			Assert.All(zero.Segments, segment => Assert.Equal(0, segment.Fraction));
			JourneyBarstackViewModel active = Reduce("{\"barstack\":4,\"name\":\"Files\",\"values\":[25,75,900]}");
			Assert.Equal(100, active.Total);
			Assert.Equal(0.25, active.CompletedFraction);
			Assert.Equal(new[] { "Retained", "Remaining" }, active.Segments.Select(segment => segment.Label));
			Assert.Equal(new[] { 0.25, 0.75 }, active.Segments.Select(segment => segment.Fraction));
		}

		[Theory]
		[InlineData("999,1,0", ">99% complete")]
		[InlineData("1000000000000000000,1,0", ">99% complete")]
		[InlineData("990,10,0", "99% complete")]
		[InlineData("1000,0,0", "100% complete")]
		public void Completion_label_reserves_one_hundred_percent_for_zero_remaining_work(string values, string expected)
		{
			JourneyBarstackViewModel bar = Reduce("{\"barstack\":4,\"name\":\"Files\",\"values\":[" + values + "]}");
			Assert.Equal(expected, bar.CompletionText);
		}

		[Theory]
		[InlineData("{\"barstack\":4,\"name\":\"Files\",\"values\":[10]}")]
		[InlineData("{\"barstack\":4,\"name\":\"Files\",\"values\":[10,20,30,40]}")]
		[InlineData("{\"barstack\":4,\"name\":\"Files\",\"values\":[-1,10,0]}")]
		[InlineData("{\"barstack\":4,\"name\":\"Files\",\"values\":[1e308,1e308,0]}")]
		[InlineData("{\"barstack\":4,\"name\":\"Files\",\"values\":[1e999,20,0]}")]
		[InlineData("{\"barstack\":4,\"name\":\"Bytes\",\"values\":[10,20,0]}")]
		[InlineData("{\"barstack\":40,\"name\":\"Files\",\"values\":[10,20,0]}")]
		[InlineData("{\"label_barstack\":4,\"name\":\"Bytes\",\"label\":\"Wrong\",\"value\":100}")]
		public void Malformed_or_unmatched_updates_preserve_the_last_valid_display(string update)
		{
			JourneyBarstackViewModel bar = Reduce("{\"barstack\":4,\"name\":\"Files\",\"values\":[25,75,0]}", update);
			Assert.Equal(100, bar.Total);
			Assert.Equal(new double[] { 25, 75 }, bar.Segments.Select(segment => segment.Value));
			Assert.Null(bar.Label);
		}

		[AvaloniaFact]
		public void Narrow_view_preserves_category_values_and_tooltips_for_tiny_segments()
		{
			Application app = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			app.Styles.Add(theme);
			Window? window = null;
			try
			{
				Journey journey = Live();
				using JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
				Publish(journey, Fixture());
				JourneyBarstackViewModel files = row.Phases.Single(phase => phase.Id == 3).Barstacks.Single(bar => bar.Name == "Files");
				JourneyBarstackView view = new JourneyBarstackView { DataContext = files };
				window = new Window { Width = 380, Height = 320, Content = view };
				window.Show();
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				Grid segments = Assert.IsType<Grid>(view.FindControl<Grid>("_segments"));
				Assert.Equal(2, segments.Children.Count);
				Border tiny = Assert.IsType<Border>(segments.Children[1]);
				Assert.InRange(tiny.Bounds.Width, 0, 1);
				Assert.Equal(files.Segments.Single(segment => segment.Label == "Perforce").Detail, ToolTip.GetTip(tiny));
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Perforce: 848 Files (<1%)" && text.IsVisible);
				Assert.DoesNotContain(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Harvested: 0 Files (0%)" && text.IsVisible);
				Assert.Contains("Harvested: 0 Files (0%)", Assert.IsType<string>(ToolTip.GetTip(view)));
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "100% complete");
				JourneyBarstackViewModel disk = Assert.Single(row.Phases.Single(phase => phase.Id == 4).Barstacks);
				view.DataContext = disk;
				window.UpdateLayout();
				Assert.Equal(3, segments.Children.Count);
				Assert.DoesNotContain(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "100% complete");
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "[workspace] 2.00 TBytes");
				Assert.Contains("Needed: 0 B (0%)", Assert.IsType<string>(ToolTip.GetTip(view)));
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == disk.Segments.Single(segment => segment.Label == "Free").Detail);
				view.DataContext = Reduce("{\"barstack\":4,\"name\":\"Files\",\"values\":[0,0,0]}");
				Assert.False(view.IsVisible);
				Assert.Empty(segments.Children);
			}
			finally
			{
				window?.Close();
				app.Styles.Remove(theme);
			}
		}

		[AvaloniaFact]
		public void Summary_cards_reflow_below_phases_and_preserve_independent_log_scrolling()
		{
			Application app = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			app.Styles.Add(theme);
			Window? window = null;
			try
			{
				Journey journey = Live();
				using JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
				Publish(journey, Fixture());
				JourneyDetailView detail = new JourneyDetailView { DataContext = row };
				// Match the interactive fixture's toolbar, status line and outer margin.
				StackPanel toolbar = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 12, Margin = new Thickness(0, 0, 0, 12) };
				foreach (string label in new[] { "Live 41%", "Complete live", "Replay history", "Small window", "Close fixture" })
				{
					toolbar.Children.Add(new Button { Content = label });
				}
				Grid host = new Grid { RowDefinitions = new RowDefinitions("Auto,Auto,*"), Margin = new Thickness(16) };
				host.Children.Add(toolbar);
				TextBlock status = new TextBlock { Text = "No cancellation requested" };
				Grid.SetRow(status, 1);
				host.Children.Add(status);
				Grid.SetRow(detail, 2);
				host.Children.Add(detail);
				window = new Window { Width = 1120, Height = 1000, Content = host };
				window.Show();
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				ScrollViewer phases = Assert.IsType<ScrollViewer>(detail.FindControl<ScrollViewer>("_phaseScroll"));
				ScrollViewer raw = Assert.IsType<ScrollViewer>(detail.FindControl<ScrollViewer>("_rawOutput"));
				JourneyBarstackView[] bars = detail.GetVisualDescendants().OfType<JourneyBarstackView>().ToArray();
				Assert.Equal(4, bars.Length);
				
				ItemsControl phaseList = Assert.IsType<ItemsControl>(detail.FindControl<ItemsControl>("_phaseList"));
				Border phasePanel = Assert.IsType<Border>(detail.FindControl<Border>("_phasePanel"));
				ItemsControl cards = Assert.IsType<ItemsControl>(detail.FindControl<ItemsControl>("_summaryCards"));
				Assert.Equal(2, cards.ItemCount);
				Assert.Empty(phaseList.GetVisualDescendants().OfType<JourneyBarstackView>());
				Assert.True(phases.Viewport.Height > raw.Viewport.Height, "Wide layouts give the summary pane more room than the raw log.");
				Assert.True(cards.Bounds.X >= phasePanel.Bounds.Right, "Wide summaries belong beside the phases.");
				Assert.Contains(phaseList.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == row.Phases[5].FailureMessage && text.IsVisible);
				Assert.Contains(cards.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Perforce: 848 Files (<1%)" && text.IsVisible);
				window.Width = 824;
				window.Height = 480;
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				Assert.True(cards.Bounds.Y >= phasePanel.Bounds.Bottom, "Narrow summaries belong below all phases.");
				Assert.True(raw.Viewport.Height >= 100, "Fixture controls must leave a readable raw log viewport.");
				Assert.True(phases.Extent.Height > phases.Viewport.Height);
				row.IsFollowingLog = false;
				raw.Offset = default;
				window.UpdateLayout();
				Assert.True(raw.Extent.Height > raw.Viewport.Height);
				phases.Offset = new Vector(0, 60);
				window.UpdateLayout();
				Vector phaseOffset = phases.Offset;
				Assert.True(phaseOffset.Y > 0);
				Assert.Equal(0, raw.Offset.Y);
				raw.Offset = new Vector(0, 60);
				window.UpdateLayout();
				Assert.True(raw.Offset.Y > 0);
				Assert.Equal(phaseOffset, phases.Offset);
				window.Width = 1120;
				window.Height = 900;
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				Assert.True(cards.Bounds.X >= phasePanel.Bounds.Right, "Returning wide restores the summary column.");
			}
			finally
			{
				window?.Close();
				app.Styles.Remove(theme);
			}
		}

		static OutputLine[] Lines(params string[] lines) => lines.Select(text => new OutputLine(text, OutputSource.StdOut)).ToArray();

		[AvaloniaFact]
		public void Summary_cards_preserve_phase_ownership_and_work_totals_independently_of_overall_progress()
		{
			Journey journey = Live();
			using JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
			Publish(journey, Lines(
				"{\"step_list\":20,\"msg\":\"First sync\"}",
				"{\"step_list\":8,\"msg\":\"Second sync\"}",
				"{\"step_barstack\":42,\"name\":\"Files\",\"categories\":[\"Retained\",\"Remaining\"],\"list_idx\":8}",
				"{\"step_barstack\":11,\"name\":\"Files\",\"categories\":[\"Retained\",\"Remaining\"],\"list_idx\":20}",
				"{\"barstack\":42,\"name\":\"Files\",\"values\":[25,75]}",
				"{\"barstack\":11,\"name\":\"Files\",\"values\":[0,900]}",
				"{\"bar\":41,\"step\":8}"));
			Assert.Equal(41, row.OverallProgress);
			Assert.Equal(new[] { 20, 8 }, row.SummaryCards.Select(card => card.Phase.Id));
			Assert.Equal(new[] { "1. First sync", "2. Second sync" }, row.SummaryCards.Select(card => card.OwnerText));
			Assert.Equal(new double[] { 900, 100 }, row.SummaryCards.Select(card => Assert.Single(card.Barstacks).Total));
			Assert.Equal(new[] { "0% complete", "25% complete" }, row.SummaryCards.Select(card => Assert.Single(card.Barstacks).CompletionText));
			Assert.All(row.SummaryCards, card => Assert.Same(row.Phases.Single(phase => phase.Id == card.Phase.Id).Barstacks[0], card.Barstacks[0]));
		}

		[AvaloniaFact]
		public void Log_follow_handles_append_pause_resume_resize_and_view_lifecycle()
		{
			Application app = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			app.Styles.Add(theme);
			Window? window = null;
			try
			{
				Journey journey = Live();
				using JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
				Publish(journey, Fixture());
				Publish(journey, Enumerable.Range(0, 200).Select(index => new OutputLine($"Visible log line {index}", OutputSource.StdOut)));
				JourneyDetailView detail = new JourneyDetailView { DataContext = row };
				window = new Window { Width = 1120, Height = 800, Content = detail };
				window.Show();
				Settle(window);
				ScrollViewer raw = Assert.IsType<ScrollViewer>(detail.FindControl<ScrollViewer>("_rawOutput"));
				AssertFollowing(row, raw);
				Publish(journey, Lines("new output while following"));
				Settle(window);
				AssertFollowing(row, raw);
				row.ToggleLogFollow();
				raw.Offset = new Vector(0, 50);
				Settle(window);
				Vector paused = raw.Offset;
				Assert.True(paused.Y > 0 && paused.Y < raw.Extent.Height - raw.Viewport.Height, "Pause must be tested inside a scrollable log, away from either end.");
				Publish(journey, Lines("new output while paused"));
				Settle(window);
				Assert.False(row.IsFollowingLog);
				Assert.Equal(paused, raw.Offset);
				row.ToggleLogFollow();
				Settle(window);
				AssertFollowing(row, raw);
				window.Height = 1000;
				Settle(window);
				AssertFollowing(row, raw);
				window.Width = 824;
				window.Height = 480;
				Settle(window);
				AssertFollowing(row, raw);
				raw.Offset = new Vector(0, raw.Offset.Y - 40);
				Settle(window);
				Assert.False(row.IsFollowingLog);

				Journey next = Live();
				using JourneyViewModel nextRow = new JourneyViewModel(new NullUnrealOnboardCoordinator(), next);
				Publish(next, Fixture().Take(24));
				detail.DataContext = nextRow;
				Settle(window);
				AssertFollowing(nextRow, raw);
				nextRow.IsFollowingLog = false;
				raw.Offset = new Vector(0, 25);
				Settle(window);
				Vector nextOffset = raw.Offset;
				row.IsFollowingLog = true;
				Settle(window);
				Assert.Equal(nextOffset, raw.Offset);

				window.Content = null;
				nextRow.IsFollowingLog = true;
				Assert.Equal(nextOffset, raw.Offset);
				window.Content = detail;
				Settle(window);
				AssertFollowing(nextRow, raw);

				Journey empty = Live();
				using JourneyViewModel emptyRow = new JourneyViewModel(new NullUnrealOnboardCoordinator(), empty);
				detail.DataContext = emptyRow;
				Publish(empty, Lines("{\"step_list\":9,\"msg\":\"No summary data\"}"));
				window.Width = 1120;
				Settle(window);
				Assert.False(Assert.IsType<ItemsControl>(detail.FindControl<ItemsControl>("_summaryCards")).IsVisible);
				Assert.Single(Assert.IsType<Grid>(detail.FindControl<Grid>("_progressColumns")).ColumnDefinitions);
				AssertFollowing(emptyRow, raw);
			}
			finally
			{
				window?.Close();
				app.Styles.Remove(theme);
			}
		}

		static void Settle(Window window)
		{
			window.UpdateLayout();
			Dispatcher.UIThread.RunJobs();
			window.UpdateLayout();
			Dispatcher.UIThread.RunJobs();
		}

		static void AssertFollowing(JourneyViewModel row, ScrollViewer raw)
		{
			Assert.True(row.IsFollowingLog);
			Assert.InRange(Math.Abs(raw.Offset.Y - Math.Max(0, raw.Extent.Height - raw.Viewport.Height)), 0, 1);
		}

		static JourneyBarstackViewModel Reduce(params string[] updates)
		{
			OnboardProgress progress = new OnboardProgress();
			JourneyBarstacks bars = new JourneyBarstacks();
			progress.Append(new OutputLine("{\"step_barstack\":4,\"name\":\"Files\",\"categories\":[\"Retained\",\"Remaining\",\"Removed\"],\"list_idx\":3}", OutputSource.StdOut), 0);
			for (int index = 0; index < updates.Length; index++)
			{
				progress.Append(new OutputLine(updates[index], OutputSource.StdOut), index + 1);
				bars.Apply(progress.Snapshot);
			}
			return Assert.Single(bars.ForPhase(3));
		}
	}
}
