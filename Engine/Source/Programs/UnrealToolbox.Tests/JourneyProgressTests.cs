// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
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
			Assert.Equal(new[] { 40, 7 }, row.Phases.Select(phase => phase.Id));
			Assert.Equal(new[] { 1, 2 }, row.Phases.Select(phase => phase.Number));
			Assert.True(row.Phases[0].IsCompleted);
			Assert.True(row.Phases[1].IsActive);
			IReadOnlyList<JourneyPhaseViewModel> phases = row.Phases;
			journey.Output.Publish(Line("ordinary output"));
			Assert.Same(phases, row.Phases);
		}

		[AvaloniaFact]
		public void Disposal_releases_both_subscriptions_and_discards_posted_progress()
		{
			Journey journey = Live();
			JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
			bool idle = false;
			journey.Output.WhenIdle(() => idle = true);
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
		public void Detail_renders_phase_status_progress_failure_and_preserves_raw_output_and_actions()
		{
			Application app = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			app.Styles.Add(theme);
			Window? window = null;
			Journey journey = Live();
			RecordingCoordinator coordinator = new RecordingCoordinator();
			using JourneyViewModel row = new JourneyViewModel(coordinator, journey);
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
				ItemsControl phases = Assert.IsType<ItemsControl>(detail.FindControl<ItemsControl>("_phaseList"));
				Assert.Equal(8, phases.ItemCount);
				TextBlock active = Assert.Single(phases.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Active");
				Assert.True(active.IsVisible);
				Assert.Contains("running", active.Classes);
				Assert.Contains(detail.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Ordinary output remains readable" && text.IsVisible);
				Button cancel = Assert.Single(detail.GetVisualDescendants().OfType<Button>(), button => Equals(button.Content, "Cancel"));
				Assert.True(cancel.IsVisible);
				Assert.NotNull(cancel.Command);
				cancel.Command.Execute(null);
				Assert.Equal(journey.Id, coordinator.CancelledId);
				Button log = Assert.Single(detail.GetVisualDescendants().OfType<Button>(), button => button.Content is string text && text.StartsWith("Open log location", StringComparison.Ordinal));
				Assert.True(log.IsEnabled);
				Assert.NotNull(log.Command);
				log.Command.Execute(null);
				Assert.Equal(journey.Id, coordinator.OpenedLogId);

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
			public string? OpenedLogId { get; private set; }
			public void Cancel(string journeyId) => CancelledId = journeyId;
			public void OpenJourneyLogLocation(string journeyId) => OpenedLogId = journeyId;
			public IReadOnlyList<Journey> Active => Array.Empty<Journey>();
			public event Action<Journey>? StateChanged { add { } remove { } }
			public event Action? CatalogChanged { add { } remove { } }
			public event Action<Journey>? JourneyAdded { add { } remove { } }
			public event Action? HistoryChanged { add { } remove { } }
			public IReadOnlyList<JourneySummary> History => Array.Empty<JourneySummary>();
			public Task RefreshHistoryAsync(CancellationToken ct) => Task.CompletedTask;
			public Journey? LoadPastJourney(string journeyId) => null;
			public void OpenJourneysRootLocation() { }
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
