// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.IO;
using System.Text;
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Threading;
using Avalonia.VisualTree;
using FluentAvalonia.Styling;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class JourneyProgressTests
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
		static OutputLine Line(string text) => new OutputLine(text, OutputSource.StdOut);
		static BoardingPass Pass() => new BoardingPass("progress-fixture", "{\"version\":\"v0.02\"}", "//Fixture/Main");
		static Journey Live() => new Journey("progress-live", "Progress fixture", Pass(), new FlightPlanContext(), Array.Empty<ResolvedLeg>());
		static Journey Past(IReadOnlyList<OutputLine> lines) => Journey.FromRecord(new JourneyRecord
		{
			Id = "progress-past",
			DisplayName = "Progress fixture",
			PackageIdentifier = "progress-fixture",
			Status = JourneyState.Completed,
			CreatedAt = new DateTimeOffset(2026, 9, 17, 22, 0, 0, TimeSpan.Zero),
			FlightPlan = new Dictionary<string, JsonNode>(),
		}, Pass(), Array.Empty<ResolvedLeg>(), lines);

		static void PublishThrough41(Journey journey)
		{
			foreach (OutputLine line in Fixture())
			{
				journey.Output.Publish(line);
				if (journey.Output.Progress.Percent == 41)
				{
					break;
				}
			}
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void Live_output_and_progress_notifications_are_deferred_until_publish_returns(bool progress)
		{
			Journey journey = Live();
			using JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
			bool publishing = false;
			bool notifiedDuringPublish = false;
			List<bool> notificationThreads = new List<bool>();
			row.Lines.CollectionChanged += (_, _) =>
			{
				notifiedDuringPublish |= publishing;
				notificationThreads.Add(Dispatcher.UIThread.CheckAccess());
			};
			row.PropertyChanged += (_, args) =>
			{
				if (args.PropertyName == nameof(JourneyViewModel.Phases))
				{
					notifiedDuringPublish |= publishing;
					notificationThreads.Add(Dispatcher.UIThread.CheckAccess());
				}
			};
			publishing = true;
			journey.Output.Publish(Line(progress ? "{\"step_list\":0,\"msg\":\"First\"}" : "ordinary output"));
			publishing = false;
			Assert.False(notifiedDuringPublish);
			Assert.Empty(row.Lines);
			Dispatcher.UIThread.RunJobs();
			Assert.NotEmpty(notificationThreads);
			Assert.All(notificationThreads, onUiThread => Assert.True(onUiThread));
			Assert.Single(row.Lines);
			Assert.Equal(progress ? 1 : 0, row.Phases.Count);
		}

		[AvaloniaFact]
		public void Worker_updates_render_eight_phases_with_CleanSync_active_on_the_UI_thread()
		{
			Journey journey = Live();
			using JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
			Thread worker = new Thread(() => PublishThrough41(journey));
			worker.Start();
			Assert.True(worker.Join(TimeSpan.FromSeconds(5)));
			Assert.Empty(row.Phases);
			Dispatcher.UIThread.RunJobs();

			Assert.True(row.HasStructuredProgress);
			Assert.Equal(41, row.OverallProgress);
			Assert.Equal("41% complete", row.ProgressText);
			Assert.Equal(8, row.Phases.Count);
			JourneyPhaseViewModel active = Assert.Single(row.Phases, phase => phase.IsActive);
			Assert.Equal(3, active.Id);
			Assert.Equal(4, active.Number);
			Assert.Equal("CleanSync: Retain existing, harvest local files, sync from p4", active.Label);
			Assert.Equal("Active", active.StatusText);
			Assert.All(row.Phases.Take(3), phase => Assert.True(phase.IsCompleted));
			Assert.All(row.Phases.Skip(4), phase => Assert.True(phase.IsPending));
			Assert.Equal(journey.Output.Snapshot.Count, row.Lines.Count);
		}

		[AvaloniaFact]
		public void Replayed_history_matches_live_progress_and_keeps_the_nonfatal_failure_after_success()
		{
			Journey live = Live();
			using JourneyViewModel liveRow = new JourneyViewModel(new NullUnrealOnboardCoordinator(), live);
			live.TryTransition(JourneyState.Running);
			foreach (OutputLine line in Fixture())
			{
				live.Output.Publish(line);
			}
			live.TryTransition(JourneyState.Completed);
			liveRow.Refresh();
			Dispatcher.UIThread.RunJobs();
			using JourneyViewModel history = new JourneyViewModel(new NullUnrealOnboardCoordinator(), Past(Fixture()), isHistorical: true);

			Assert.Equivalent(liveRow.Phases, history.Phases, strict: true);
			Assert.Equal(100, history.OverallProgress);
			Assert.Equal(liveRow.OverallProgress, history.OverallProgress);
			Assert.True(liveRow.IsCompleted);
			Assert.True(history.IsCompleted);
			JourneyPhaseViewModel failed = Assert.Single(history.Phases, phase => phase.IsFailed);
			Assert.Equal(5, failed.Id);
			Assert.Equal("Reported failure", failed.StatusText);
			Assert.Equal("non fatal error, skipping: Match UGS sync with completed CleanSync (ok to fail)", failed.FailureMessage);
			Assert.True(failed.HasFailureMessage);
			Assert.Equal(Fixture().Select(line => line.Text), history.Lines.Cast<RawOutputLineViewModel>().Select(line => line.Text));
			Assert.False(history.CanCancel);
		}

		[AvaloniaFact]
		public void Display_numbers_follow_definition_order_and_keep_protocol_ids()
		{
			Journey journey = Live();
			using JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
			journey.Output.Publish(Line("{\"step_list\":40,\"msg\":\"First\"}"));
			journey.Output.Publish(Line("{\"step_list\":7,\"msg\":\"Second\"}"));
			journey.Output.Publish(Line("{\"bar\":50,\"step\":7}"));
			Dispatcher.UIThread.RunJobs();
			Assert.Equal(new[] { 40, 7 }, row.Phases.Select(phase => phase.Id));
			Assert.Equal(new[] { 1, 2 }, row.Phases.Select(phase => phase.Number));
			Assert.True(row.Phases[0].IsCompleted);
			Assert.True(row.Phases[1].IsActive);
			IReadOnlyList<JourneyPhaseViewModel> phases = row.Phases;
			journey.Output.Publish(Line("ordinary output"));
			Dispatcher.UIThread.RunJobs();
			Assert.Same(phases, row.Phases);
		}

		[AvaloniaFact]
		public void Disposal_releases_both_subscriptions_and_discards_posted_progress()
		{
			Journey journey = Live();
			JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
			bool idle = false;
			journey.Output.WhenIdleInline(() => idle = true);
			Thread worker = new Thread(() => PublishThrough41(journey));
			worker.Start();
			Assert.True(worker.Join(TimeSpan.FromSeconds(5)));
			Assert.False(idle);
			row.Dispose();
			Assert.True(idle);
			Dispatcher.UIThread.RunJobs();
			Assert.Empty(row.Phases);
			Assert.Empty(row.Lines);
			journey.Output.Publish(Line("{\"bar\":100,\"step\":7}"));
			Assert.Empty(row.Phases);
		}

		[AvaloniaFact]
		public void Log_messages_match_Connect_for_live_history_and_popout_without_changing_raw_output()
		{
			OutputLine[] input = new[]
			{
				Line("2026-09-21 " + """{"msg":"Starting sync"}"""),
				Line("""{"step_barstack":0,"msg":"step_barstack"}"""),
				Line("""{"msg":"label_barstack"}"""),
				Line("""{"msg":"barstack"}"""),
				Line("""{"bar":42}"""),
				Line("""{"msg":""}"""),
				Line("""{"msg":{"count":2}}"""),
				Line("""{"\u0065rror":1,"msg":"Synthetic failure"}"""),
				new OutputLine("""{"msg":"Ordinary message on stderr"}""", OutputSource.StdErr),
				Line("Plain process output"),
				Line("{incomplete"),
			};
			Journey journey = Live();
			using JourneyViewModel live = new JourneyViewModel(new RecordingCoordinator(), journey);
			foreach (OutputLine line in input)
			{
				journey.Output.Publish(line);
			}
			Dispatcher.UIThread.RunJobs();
			using JourneyViewModel history = new JourneyViewModel(new RecordingCoordinator(), Past(input), isHistorical: true);
			using JourneyViewModel popout = history.CloneForWindow();
			foreach (JourneyViewModel row in new[] { live, history, popout })
			{
				Assert.False(row.ShowRawOutput);
				Assert.Same(row.LogLines, row.DisplayedLines);
				LogOutputLineViewModel[] messages = row.LogLines.Cast<LogOutputLineViewModel>().ToArray();
				Assert.Equal(new[] { "Starting sync", "{\"count\":2}", "Synthetic failure", "Ordinary message on stderr", "Plain process output", "{incomplete" }, messages.Select(message => message.Text));
				Assert.True(messages[2].IsError);
				Assert.False(messages[3].IsError);
				Assert.Equal("> Starting sync", messages[0].DisplayText);
				row.ShowRawOutput = true;
				Assert.Same(row.Lines, row.DisplayedLines);
				Assert.Equal(input.Select(line => line.Text), row.Lines.Cast<RawOutputLineViewModel>().Select(line => line.Text));
				row.ShowRawOutput = false;
				Assert.Equal(6, row.DisplayedLines.Count);
			}
			Assert.Equal(input, journey.Output.Snapshot);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Readable_export_keeps_snapshot_identity_and_message_order(bool historical)
		{
			OutputLine[] input = new[] { Line("""{"msg":"Starting sync"}"""), Line("""{"msg":"barstack"}"""), Line("plain output") };
			Journey journey = historical ? Past(input) : Live();
			if (!historical)
			{
				foreach (OutputLine line in input)
				{
					journey.Output.Publish(line);
				}
			}
			using JourneyViewModel row = new JourneyViewModel(new RecordingCoordinator(), journey, isHistorical: historical);
			using MemoryStream destination = new MemoryStream();
			destination.Write(Encoding.UTF8.GetBytes(new string('x', 8192)));
			await row.SaveReadableLogAsync(() =>
			{
				if (!historical)
				{
					journey.Output.Publish(Line("Arrived after export started"));
				}
				return Task.FromResult<Stream?>(destination);
			});
			string exported = Encoding.UTF8.GetString(destination.ToArray());
			Assert.Contains($"Journey: {row.DisplayName}", exported);
			Assert.Contains($"Journey ID: {row.Id}", exported);
			Assert.EndsWith($"> Starting sync{Environment.NewLine}> plain output{Environment.NewLine}", exported);
			Assert.DoesNotContain("Arrived after export started", exported);
			Assert.Equal("Readable log saved.", row.LogExportStatus);
			Assert.False(row.IsSavingLog);
			Assert.Equal(input, journey.Output.Snapshot.Take(input.Length));
		}

		[AvaloniaFact]
		public async Task Readable_export_handles_empty_cancelled_and_unwritable_destinations()
		{
			Journey journey = Live();
			using JourneyViewModel row = new JourneyViewModel(new RecordingCoordinator(), journey);
			await row.SaveReadableLogAsync(() => throw new InvalidOperationException("Picker must not open without output"));
			Assert.Equal("No output is available to save yet.", row.LogExportStatus);
			journey.Output.Publish(Line("Synthetic output"));
			await row.SaveReadableLogAsync(() => Task.FromResult<Stream?>(null));
			Assert.Null(row.LogExportStatus);
			Assert.False(row.IsSavingLog);
			await row.SaveReadableLogAsync(() => throw new OperationCanceledException());
			Assert.Equal("Log export cancelled.", row.LogExportStatus);
			await row.SaveReadableLogAsync(() => Task.FromResult<Stream?>(new MemoryStream(new byte[1], writable: false)));
			Assert.StartsWith("Could not save", row.LogExportStatus);
			Assert.False(row.IsSavingLog);
			Assert.Equal(JourneyState.Queued, journey.State);
			Assert.Single(journey.Output.Snapshot);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void Large_log_realizes_only_visible_lines_when_reopening_detail(bool historical)
		{
			Application app = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			app.Styles.Add(theme);
			OutputLine[] input = Enumerable.Range(0, 5000).Select(index => Line($"Synthetic output line {index}")).ToArray();
			Journey journey = historical ? Past(input) : Live();
			if (!historical)
			{
				foreach (OutputLine line in input)
				{
					journey.Output.Publish(line);
				}
			}
			using JourneyViewModel row = new JourneyViewModel(new RecordingCoordinator(), journey, isHistorical: historical);
			Dispatcher.UIThread.RunJobs();
			Window window = new Window { Width = 824, Height = 500 };
			JourneyDetailView detail = new JourneyDetailView { DataContext = row };
			try
			{
				window.Show();
				for (int visit = 0; visit < 2; visit++)
				{
					window.Content = detail;
					window.UpdateLayout();
					Dispatcher.UIThread.RunJobs();
					ItemsControl lines = Assert.IsType<ItemsControl>(detail.FindControl<ItemsControl>("_logLines"));
					int realized = lines.GetVisualDescendants().OfType<TextBlock>().Count();
					Assert.True(realized > 0 && realized < 200, $"Expected only visible log controls, found {realized} for {input.Length} lines.");
					Assert.Equal(input.Length, row.LogLines.Count);
					Assert.Contains(lines.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "> Synthetic output line 4999");
					row.ShowRawOutput = true;
					window.UpdateLayout();
					Dispatcher.UIThread.RunJobs();
					Assert.True(lines.GetVisualDescendants().OfType<TextBlock>().Count() < 200);
					Assert.Contains(lines.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Synthetic output line 4999");
					row.ShowRawOutput = false;
					row.IsFollowingLog = false;
					ScrollViewer scroll = Assert.IsType<ScrollViewer>(detail.FindControl<ScrollViewer>("_rawOutput"));
					scroll.Offset = default;
					window.UpdateLayout();
					Dispatcher.UIThread.RunJobs();
					Assert.Contains(lines.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "> Synthetic output line 0");
					row.IsFollowingLog = true;
					window.UpdateLayout();
					Dispatcher.UIThread.RunJobs();
					Assert.Contains(lines.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "> Synthetic output line 4999");
					window.Content = null;
				}
				if (!historical)
				{
					window.Content = detail;
					window.UpdateLayout();
					Dispatcher.UIThread.RunJobs();
					ItemsControl lines = Assert.IsType<ItemsControl>(detail.FindControl<ItemsControl>("_logLines"));
					ScrollViewer scroll = Assert.IsType<ScrollViewer>(detail.FindControl<ScrollViewer>("_rawOutput"));
					journey.Output.Publish(Line("New live tail"));
					Dispatcher.UIThread.RunJobs();
					window.UpdateLayout();
					Dispatcher.UIThread.RunJobs();
					Assert.Contains(lines.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "> New live tail");
					scroll.Offset = default;
					window.UpdateLayout();
					Dispatcher.UIThread.RunJobs();
					Assert.False(row.IsFollowingLog);
					journey.Output.Publish(Line("Output while paused"));
					Dispatcher.UIThread.RunJobs();
					window.UpdateLayout();
					Dispatcher.UIThread.RunJobs();
					Assert.Equal(0, scroll.Offset.Y);
					Assert.Contains(lines.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "> Synthetic output line 0");
					row.IsFollowingLog = true;
					window.UpdateLayout();
					Dispatcher.UIThread.RunJobs();
					Assert.Contains(lines.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "> Output while paused");
					Assert.True(lines.GetVisualDescendants().OfType<TextBlock>().Count() < 200);
				}
			}
			finally
			{
				window.Close();
				app.Styles.Remove(theme);
			}
		}
		[AvaloniaFact]
		public void Detail_renders_phase_status_progress_failure_and_preserves_raw_output_and_actions()
		{
			Application app = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			app.Styles.Add(theme);
			Window? window = null;
			Journey journey = Live();
			RecordingCoordinator coordinator = new RecordingCoordinator();
			string? openedLogId = null;
			using JourneyViewModel row = new JourneyViewModel(coordinator, journey, openLog: id => openedLogId = id);
			try
			{
				JourneyDetailView detail = new JourneyDetailView { DataContext = row };
				window = new Window { Width = 1100, Height = 850, Content = detail };
				window.Show();
				window.UpdateLayout();
				Assert.False(Assert.IsType<Border>(detail.FindControl<Border>("_progressSection")).IsVisible);
				journey.TryTransition(JourneyState.Running);
				row.Refresh();
				journey.Output.Publish(Line("Ordinary output remains readable"));
				PublishThrough41(journey);
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();

				ProgressBar progress = Assert.IsType<ProgressBar>(detail.FindControl<ProgressBar>("_overallProgress"));
				Assert.True(progress.IsVisible);
				Assert.Equal(41, progress.Value);
				ItemsControl logLines = Assert.IsType<ItemsControl>(detail.FindControl<ItemsControl>("_logLines"));
				Assert.Same(row.LogLines, logLines.ItemsSource);
				TextBlock message = Assert.Single(logLines.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "> Ordinary output remains readable");
				Assert.Equal(Avalonia.Media.TextWrapping.NoWrap, message.TextWrapping);
				Avalonia.Controls.Primitives.ToggleButton rawToggle = Assert.Single(detail.GetVisualDescendants().OfType<Avalonia.Controls.Primitives.ToggleButton>(), button => Equals(button.Content, "Raw output"));
				rawToggle.IsChecked = true;
				Assert.True(row.ShowRawOutput);
				Assert.Same(row.Lines, logLines.ItemsSource);
				window.UpdateLayout();
				Assert.Contains(logLines.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == Fixture()[0].Text);
				rawToggle.IsChecked = false;
				window.UpdateLayout();
				Assert.Same(row.LogLines, logLines.ItemsSource);
				ItemsControl phases = Assert.IsType<ItemsControl>(detail.FindControl<ItemsControl>("_phaseList"));
				Assert.Equal(8, phases.ItemCount);
				TextBlock active = Assert.Single(phases.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Active");
				Assert.True(active.IsVisible);
				Assert.Contains("running", active.Classes);
				Assert.Contains(detail.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "> Ordinary output remains readable" && text.IsVisible);
				Button cancel = Assert.Single(detail.GetVisualDescendants().OfType<Button>(), button => Equals(button.Content, "Cancel"));
				Assert.True(cancel.IsVisible);
				Assert.NotNull(cancel.Command);
				cancel.Command.Execute(null);
				Assert.Equal(journey.Id, coordinator.CancelledId);
				Button log = Assert.Single(detail.GetVisualDescendants().OfType<Button>(), button => button.Content is string text && text.StartsWith("Replay data (JSONL)", StringComparison.Ordinal));
				Assert.True(log.IsEnabled);
				Assert.NotNull(log.Command);
				log.Command.Execute(null);
				Assert.Equal(journey.Id, openedLogId);

				foreach (OutputLine line in Fixture().Skip(21))
				{
					journey.Output.Publish(line);
				}
				journey.TryTransition(JourneyState.Completed);
				row.Refresh();
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				Assert.Equal(100, progress.Value);
				Assert.False(cancel.IsVisible);
				TextBlock failure = Assert.Single(phases.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Reported failure");
				Assert.True(failure.IsVisible);
				Assert.Contains("failed", failure.Classes);
				Assert.Contains(phases.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == row.Phases[5].FailureMessage && text.IsVisible);

				window.Width = 824;
				window.Height = 400;
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				ScrollViewer rawOutput = Assert.IsType<ScrollViewer>(detail.FindControl<ScrollViewer>("_rawOutput"));
				ScrollViewer phaseScroll = Assert.IsType<ScrollViewer>(detail.FindControl<ScrollViewer>("_phaseScroll"));
				Assert.True(rawOutput.Viewport.Height >= 120, "A small window must retain a usable raw output viewport.");
				Assert.True(phaseScroll.Viewport.Height < phaseScroll.Extent.Height, "Phases must scroll when constrained.");
			}
			finally
			{
				window?.Close();
				app.Styles.Remove(theme);
			}
		}

		sealed class RecordingCoordinator : IUnrealOnboardCoordinator
		{
			public string? CancelledId { get; private set; }
			public void Cancel(string journeyId) => CancelledId = journeyId;
			public Task<OnboardInputDescription> DescribeInputsAsync(string identifier, CancellationToken ct) => throw new NotSupportedException();
			public Task<OnboardInputDescription> DescribeInputsAsync(OnboardInputDraft draft, CancellationToken ct) => throw new NotSupportedException();
			public Task<OnboardPreparationResult> PrepareAsync(OnboardInputDraft draft, CancellationToken ct) => throw new NotSupportedException();
			public Journey Accept(PreparedOnboardOperation prepared, CancellationToken ct) => throw new NotSupportedException();
			public OnboardInputDraft CreateRetryDraft(Journey journey) => throw new NotSupportedException();
			public Task<JourneyResult> WaitForCompletionAsync(string journeyId, CancellationToken ct) => throw new NotSupportedException();
			public Task<JourneyResult> CancelAsync(string journeyId, CancellationToken ct) => throw new NotSupportedException();
			public Task StopAsync() => Task.CompletedTask;

			public EpicGames.Core.DirectoryReference GetJourneyDirectory(string journeyId) => throw new NotSupportedException();
			public IReadOnlyList<Journey> Active => Array.Empty<Journey>();
			public event Action<Journey>? StateChanged { add { } remove { } }
			public event Action? CatalogChanged { add { } remove { } }
			public event Action<Journey>? JourneyAdded { add { } remove { } }
			public event Action? HistoryChanged { add { } remove { } }
			public IReadOnlyList<JourneySummary> History => Array.Empty<JourneySummary>();
			public Task RefreshHistoryAsync(CancellationToken ct) => Task.CompletedTask;
			public Journey? LoadPastJourney(string journeyId) => null;
			public EpicGames.Core.DirectoryReference GetJourneysRootDirectory() => throw new NotSupportedException();
			public IReadOnlyCollection<string> Favorites => Array.Empty<string>();
			public void SaveFavorites(IEnumerable<string> identifiers) { }
			public bool DiscoverFeaturedExpanded { get; set; }
			public bool DiscoverFavoritesExpanded { get; set; }
			public string DeployToolId { get; set; } = "fixture";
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
			public Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct) => throw new NotSupportedException();
			public CatalogEntry? IngestFile(string filePath) => null;
			public IReadOnlyList<CatalogEntry> AddedFilePasses => Array.Empty<CatalogEntry>();
			public void RemoveFile(string identifier) { }
			public void RefreshCatalog() { }
			public void Enqueue(Journey journey) { }
		}
	}
}
