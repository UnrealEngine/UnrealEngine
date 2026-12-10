// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json.Nodes;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Media;
using Avalonia.Headless;
using Avalonia.Threading;
using Avalonia.VisualTree;
using FluentAvalonia.Styling;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class JourneyAttentionTests
	{
		const string Warning = "Low diskspace, holding SuperClean, free up 32.00 GBytes to resume";
		static readonly BoardingPass s_pass = new BoardingPass("attention-fixture", "{\"version\":\"v0.02\"}", "//Fixture/Main");
		static OutputLine Line(string text) => new OutputLine(text, OutputSource.StdOut);
		static async Task RenderFrameAsync(Func<bool>? until = null)
		{
			for (int attempt = 0; attempt < 30; attempt++)
			{
				await Task.Delay(150);
				AvaloniaHeadlessPlatform.ForceRenderTimerTick();
				Dispatcher.UIThread.RunJobs();
				if (until?.Invoke() != false)
				{
					return;
				}
			}
			Assert.Fail("The expected animation change was not observed within 30 frames.");
		}
		static readonly OutputLine[] s_attention =
		{
			Line("{\"step_flashing\":99,\"msg\":\"Unknown phase\"}"),
			Line("{\"step_clear\":99}"),
			Line("{\"step_list\":4,\"msg\":\"Disk Space\"}"),
			Line("{\"step_list\":8,\"msg\":\"Next phase\"}"),
			Line("{\"bar\":80,\"step\":4}"),
			Line("{\"step_flashing\":4,\"msg\":\"" + Warning + "\"}"),
			Line("{\"step_flashing\":4,\"msg\":\"" + Warning + "\"}"),
		};

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Live_and_replayed_attention_is_phase_specific_and_clear_does_not_complete(bool historical)
		{
			Journey journey = historical
				? Journey.FromRecord(new JourneyRecord
				{
					Id = "attention-past", DisplayName = "Attention fixture", PackageIdentifier = "attention-fixture",
					CreatedAt = new DateTimeOffset(2026, 9, 21, 12, 0, 0, TimeSpan.Zero),
					Status = JourneyState.Completed, FlightPlan = new Dictionary<string, JsonNode>(),
				}, s_pass, Array.Empty<ResolvedLeg>(), s_attention)
				: new Journey("attention-live", "Attention fixture", s_pass, new FlightPlanContext(), Array.Empty<ResolvedLeg>());
			if (!historical)
			{
				Assert.True(journey.TryTransition(JourneyState.Running));
				foreach (OutputLine line in s_attention)
				{
					journey.Output.Publish(line);
				}
			}
			using JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey, isHistorical: historical);
			Dispatcher.UIThread.RunJobs();
			JourneyPhaseViewModel phase = Assert.Single(row.Phases, item => item.NeedsAttention);
			Assert.Equal(4, phase.Id);
			Assert.Equal(Warning, phase.AttentionMessage);
			Assert.Equal("Needs attention", phase.StatusText);
			Assert.True(row.Phases.Single(item => item.Id == 8).IsPending);
			Assert.Equal(80, row.OverallProgress);
			Assert.Equal(s_attention, journey.Output.Snapshot);
			using JourneyViewModel attentionClone = row.CloneForWindow();
			Assert.Equal(Warning, attentionClone.Phases.Single(item => item.Id == 4).AttentionMessage);

			Application app = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			app.Styles.Add(theme);
			JourneyDetailView detail = new JourneyDetailView { DataContext = row };
			Window window = new Window { Width = 824, Height = 480, Content = detail };
			try
			{
				window.Show();
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				TextBlock warning = Assert.Single(detail.GetVisualDescendants().OfType<TextBlock>(), text => text.Classes.Contains("attentionMessage") && text.IsVisible);
				Assert.Equal(Warning, warning.Text);
				Assert.Equal(TextWrapping.Wrap, warning.TextWrapping);
				Assert.Equal(1, warning.Opacity);
				TextBlock indicator = Assert.Single(detail.GetVisualDescendants().OfType<TextBlock>(), text => text.Classes.Contains("attentionIndicator") && text.Classes.Contains("attention"));
				await RenderFrameAsync();
				await RenderFrameAsync(() => historical || indicator.Opacity != 1);
				double firstOpacity = indicator.Opacity;
				await RenderFrameAsync(() => historical || indicator.Opacity != firstOpacity);
				Assert.Equal(1, warning.Opacity);
				if (historical)
				{
					Assert.False(indicator.IsAnimating(Visual.OpacityProperty));
					Assert.Equal(1, firstOpacity);
					Assert.Equal(1, indicator.Opacity);
				}
				if (!historical)
				{
					Assert.NotEqual(firstOpacity, indicator.Opacity);
					journey.Output.Publish(Line("{\"step_clear\":4,\"msg\":\"Sufficient diskspace, resuming SuperClean\"}"));
					journey.Output.Publish(Line("{\"step_clear\":4}"));
					Dispatcher.UIThread.RunJobs();
					window.UpdateLayout();
					Assert.All(row.Phases, item => Assert.False(item.NeedsAttention));
					Assert.True(row.Phases.Single(item => item.Id == 4).IsPending);
					Assert.DoesNotContain(detail.GetVisualDescendants().OfType<TextBlock>(), text => text.Classes.Contains("attentionMessage") && text.IsVisible);
					Assert.DoesNotContain(detail.GetVisualDescendants().OfType<TextBlock>(), text => text.Classes.Contains("attentionIndicator") && text.Classes.Contains("attention"));
					TextBlock clearedIndicator = Assert.Single(detail.GetVisualDescendants().OfType<TextBlock>(), text => text.Classes.Contains("attentionIndicator") && text.Text == "1");
					Assert.False(clearedIndicator.IsAnimating(Visual.OpacityProperty));
					await RenderFrameAsync();
					Assert.Equal(1, clearedIndicator.Opacity);
					await RenderFrameAsync();
					Assert.Equal(1, clearedIndicator.Opacity);
					journey.Output.Publish(Line("{\"bar\":80,\"step\":4}"));
					Dispatcher.UIThread.RunJobs();
					Assert.True(row.Phases.Single(item => item.Id == 4).IsActive);
					using JourneyViewModel clone = row.CloneForWindow();
					Assert.False(clone.Phases.Single(item => item.Id == 4).NeedsAttention);
				}
			}
			finally
			{
				window.Close();
				app.Styles.Remove(theme);
			}
		}

		[AvaloniaTheory]
		[InlineData("Completed")]
		[InlineData("Failed")]
		[InlineData("Cancelled")]
		[InlineData("step_failed")]
		public async Task Attention_pulse_stops_when_the_journey_ends_or_the_phase_fails(string outcome)
		{
			Journey journey = new Journey("attention-end", "Attention fixture", s_pass, new FlightPlanContext(), Array.Empty<ResolvedLeg>());
			Assert.True(journey.TryTransition(JourneyState.Running));
			foreach (OutputLine line in s_attention)
			{
				journey.Output.Publish(line);
			}
			using JourneyViewModel row = new JourneyViewModel(new NullUnrealOnboardCoordinator(), journey);
			Application app = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			app.Styles.Add(theme);
			JourneyDetailView detail = new JourneyDetailView { DataContext = row };
			Window window = new Window { Width = 824, Height = 480, Content = detail };
			try
			{
				window.Show();
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				TextBlock indicator = Assert.Single(detail.GetVisualDescendants().OfType<TextBlock>(), text => text.Classes.Contains("attentionIndicator") && text.Text == "1");
				await RenderFrameAsync();
				await RenderFrameAsync(() => indicator.Opacity != 1);
				Assert.NotEqual(1, indicator.Opacity);

				if (outcome == "step_failed")
				{
					journey.Output.Publish(Line("{\"step_failed\":4,\"msg\":\"Disk check failed\"}"));
					Dispatcher.UIThread.RunJobs();
					JourneyPhaseViewModel failed = row.Phases.Single(phase => phase.Id == 4);
					Assert.True(failed.IsFailed);
					Assert.False(failed.NeedsAttention);
					Assert.Equal("Reported failure", failed.StatusText);
					Assert.Equal("Disk check failed", failed.FailureMessage);
					using JourneyViewModel clone = row.CloneForWindow();
					Assert.True(clone.Phases.Single(phase => phase.Id == 4).IsFailed);
				}
				else
				{
					Assert.True(journey.TryTransition(Enum.Parse<JourneyState>(outcome)));
					row.Refresh();
				}
				Dispatcher.UIThread.RunJobs();
				window.UpdateLayout();
				indicator = Assert.Single(detail.GetVisualDescendants().OfType<TextBlock>(), text => text.Classes.Contains("attentionIndicator") && text.Text == "1");
				Assert.False(indicator.IsAnimating(Visual.OpacityProperty));
				TextBlock warning = Assert.Single(detail.GetVisualDescendants().OfType<TextBlock>(), text => text.Classes.Contains("attentionMessage") && text.IsVisible);
				Assert.Equal(Warning, warning.Text);
				await RenderFrameAsync();
				Assert.Equal(1, indicator.Opacity);
				Assert.Equal(1, warning.Opacity);
				await RenderFrameAsync();
				Assert.Equal(1, indicator.Opacity);
				Assert.Equal(1, warning.Opacity);
			}
			finally
			{
				window.Close();
				app.Styles.Remove(theme);
			}
		}
	}
}
