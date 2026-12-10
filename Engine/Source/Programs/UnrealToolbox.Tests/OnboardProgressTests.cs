// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class OnboardProgressTests
	{
		// FORT-1155365 attachment 4776125, onboard-progress-sanitized.jsonl, copied without changes.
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

		static OutputLine Line(string text) => new OutputLine(text, OutputSource.StdOut);
		static OutputLine[] Fixture() => RealRun.Split('\n').Select(text => Line(text.TrimEnd('\r'))).ToArray();
		static OutputStore Store(params string[] lines) => new OutputStore(lines.Select(Line).ToArray());

		[Fact]
		public void Real_run_has_eight_phases_with_CleanSync_active_at_41_percent()
		{
			OutputStore store = new OutputStore(Array.Empty<OutputLine>());
			foreach (OutputLine line in Fixture())
			{
				store.Publish(line);
				if (store.Progress.Percent == 41)
				{
					break;
				}
			}

			Assert.Equal(41, store.Progress.Percent);
			Assert.Equal(8, store.Progress.Phases.Count);
			OnboardPhase active = Assert.Single(store.Progress.Phases, phase => phase.Status == OnboardPhaseStatus.Active);
			Assert.Equal(3, active.Id);
			Assert.Equal("CleanSync: Retain existing, harvest local files, sync from p4", active.Label);
			Assert.All(store.Progress.Phases.Take(3), phase => Assert.Equal(OnboardPhaseStatus.Completed, phase.Status));
			Assert.All(store.Progress.Phases.Skip(4), phase => Assert.Equal(OnboardPhaseStatus.Pending, phase.Status));
		}

		[Fact]
		public void Real_run_completion_preserves_the_nonfatal_phase_failure()
		{
			OutputStore store = new OutputStore(Fixture());

			Assert.Equal(100, store.Progress.Percent);
			OnboardPhase failed = Assert.Single(store.Progress.Phases, phase => phase.Status == OnboardPhaseStatus.Failed);
			Assert.Equal(5, failed.Id);
			Assert.Equal("non fatal error, skipping: Match UGS sync with completed CleanSync (ok to fail)", failed.FailureMessage);
			Assert.All(store.Progress.Phases.Where(phase => phase.Id != 5), phase => Assert.Equal(OnboardPhaseStatus.Completed, phase.Status));
		}

		[Fact]
		public void Noisy_incremental_delivery_and_replay_match_at_every_snapshot()
		{
			OutputStore live = new OutputStore(Array.Empty<OutputLine>());
			List<OutputLine> raw = new List<OutputLine>();
			string[] noise = ["ordinary output", "{broken json", "{\"future_record\":42}", "{\"step_list\":\"invalid\",\"msg\":1}"];
			foreach (OutputLine valid in Fixture())
			{
				foreach (OutputLine line in noise.Select(Line).Append(valid))
				{
					raw.Add(line);
					live.Publish(line);
					OutputStore replay = new OutputStore(raw);
					Assert.Equivalent(live.Progress, replay.Progress, strict: true);
					Assert.Equal(raw, live.Snapshot);
				}
			}
			Assert.Equal(33, live.Progress.Records.Count);
			Assert.Equal(100, live.Progress.Percent);
		}

		[Fact]
		public void Phase_identifiers_do_not_define_display_order()
		{
			OutputStore store = Store(
				"{\"step_list\":40,\"msg\":\"First\"}",
				"{\"step_list\":7,\"msg\":\"Second\"}",
				"{\"step_list\":19,\"msg\":\"Third\"}",
				"{\"step_list\":40,\"msg\":\"Duplicate\"}",
				"{\"bar\":41,\"step\":7}");

			Assert.Equal(new[] { 40, 7, 19 }, store.Progress.Phases.Select(phase => phase.Id));
			Assert.Equal("First", store.Progress.Phases[0].Label);
			Assert.Equal(OnboardPhaseStatus.Completed, store.Progress.Phases[0].Status);
			Assert.Equal(OnboardPhaseStatus.Active, store.Progress.Phases[1].Status);
			Assert.Equal(OnboardPhaseStatus.Pending, store.Progress.Phases[2].Status);

			store.Publish(Line("{\"step_failed\":7,\"msg\":\"nonfatal\"}"));
			store.Publish(Line("{\"bar\":100,\"step\":19}"));
			store.Publish(Line("{\"finished\":1}"));
			Assert.Equal(OnboardPhaseStatus.Failed, store.Progress.Phases[1].Status);
			Assert.Equal("nonfatal", store.Progress.Phases[1].FailureMessage);
		}

		[Fact]
		public void Undefined_step_and_standalone_bar_update_overall_progress_without_inventing_phases()
		{
			OutputStore store = Store("{\"step_list\":4,\"msg\":\"Defined\"}", "{\"bar\":25,\"step\":99}");
			Assert.Equal(25, store.Progress.Percent);
			Assert.Equal(OnboardPhaseStatus.Pending, Assert.Single(store.Progress.Phases).Status);
			store.Publish(Line("{\"bar\":30}"));
			Assert.Equal(30, store.Progress.Percent);
			Assert.Null(Assert.IsType<OnboardProgressUpdated>(store.Progress.Records[^1]).StepId);
		}

		[Fact]
		public void Real_barstack_records_preserve_identifiers_categories_large_values_and_raw_positions()
		{
			OutputStore store = new OutputStore(Fixture());
			OnboardBarstackDefined disk = Assert.Single(store.Progress.Records.OfType<OnboardBarstackDefined>(), record => record.BarstackId == 4);
			Assert.Equal(4, disk.StepId);
			Assert.Equal("Bytes", disk.Name);
			Assert.Equal(new[] { "Used", "Workspace", "Needed", "Free", "Removed" }, disk.Categories);
			OnboardBarstackUpdated update = store.Progress.Records.OfType<OnboardBarstackUpdated>().First(record => record.BarstackId == 4);
			Assert.Equal(new double[] { 1146067259392, 0, 0, 1052888887296, 0 }, update.Values);
			OnboardBarstackLabeled label = Assert.Single(store.Progress.Records.OfType<OnboardBarstackLabeled>(), record => record.BarstackId == 4);
			Assert.Equal("[workspace] 2.00 TBytes", label.Label);
			Assert.Equal(2198956146688d, label.Value);
			Assert.Contains("\"label_barstack\": 4", store.Snapshot[label.LineIndex].Text, StringComparison.Ordinal);
			Assert.Equal(4, store.Progress.Records.OfType<OnboardBarstackDefined>().Count());
		}

		[Fact]
		public void Attention_clear_waits_for_subsequent_progress_to_reactivate_the_phase()
		{
			// Attention examples from Connect StructuredLogTypes.ts, absent from the real-run extract.
			OutputStore store = Store(
				"{\"step_list\":4,\"msg\":\"Disk Space\"}",
				"{\"bar\":80,\"step\":4}",
				"{\"step_flashing\":4,\"msg\":\"Low diskspace, holding SuperClean, free up 32.00 GBytes to resume\"}",
				"{\"step_clear\":4,\"msg\":\"Sufficient diskspace, resuming SuperClean\"}");

			OnboardAttentionRaised raised = Assert.Single(store.Progress.Records.OfType<OnboardAttentionRaised>());
			OnboardAttentionCleared cleared = Assert.Single(store.Progress.Records.OfType<OnboardAttentionCleared>());
			Assert.Equal(4, raised.StepId);
			Assert.Equal(4, cleared.StepId);
			Assert.Contains("Low diskspace", raised.Message, StringComparison.Ordinal);
			Assert.Equal("Sufficient diskspace, resuming SuperClean", cleared.Message);
			Assert.True(raised.LineIndex < cleared.LineIndex);
			Assert.Null(Assert.Single(store.Progress.Phases).AttentionMessage);
			Assert.Equal(OnboardPhaseStatus.Pending, Assert.Single(store.Progress.Phases).Status);
			store.Publish(new OutputLine("{\"bar\":80,\"step\":4}", OutputSource.StdOut));
			Assert.Equal(OnboardPhaseStatus.Active, Assert.Single(store.Progress.Phases).Status);
			Assert.Equal(80, store.Progress.Percent);
		}

		[Theory]
		[InlineData("plain text")]
		[InlineData("{broken")]
		[InlineData("null")]
		[InlineData("[]")]
		[InlineData("{\"unknown\":1}")]
		[InlineData("{\"step_list\":0,\"msg\":null}")]
		[InlineData("{\"step_list\":-1,\"msg\":\"negative\"}")]
		[InlineData("{\"step_list\":2147483648,\"msg\":\"overflow\"}")]
		[InlineData("{\"bar\":41,\"step\":\"0\"}")]
		[InlineData("{\"bar\":101,\"step\":0}")]
		[InlineData("{\"bar\":1e400,\"step\":0}")]
		[InlineData("{\"step_failed\":0,\"msg\":[]}")]
		[InlineData("{\"step_barstack\":0,\"list_idx\":0,\"name\":\"Bytes\",\"categories\":[\"First\",null]}")]
		[InlineData("{\"barstack\":0,\"name\":\"Bytes\",\"values\":[1,\"bad\"]}")]
		[InlineData("{\"barstack\":0,\"name\":\"Bytes\",\"values\":[1e400]}")]
		[InlineData("{\"label_barstack\":0,\"name\":\"Bytes\",\"label\":\"size\",\"value\":null}")]
		[InlineData("{\"step_flashing\":0,\"msg\":false}")]
		[InlineData("{\"step_clear\":\"0\"}")]
		public void Invalid_records_remain_raw_and_do_not_block_later_valid_updates(string invalid)
		{
			OutputStore store = Store("{\"step_list\":0,\"msg\":\"Phase\"}");
			List<IReadOnlyList<OutputLine>> observed = new List<IReadOnlyList<OutputLine>>();
			using IDisposable subscription = store.SubscribeInline(observed.Add);
			store.Publish(Line(invalid));
			Assert.Equal(invalid, observed[^1][^1].Text);
			Assert.Single(store.Progress.Records);
			store.Publish(Line("2026-09-17T22:00:00Z {\"bar\":41,\"step\":0}"));
			Assert.Equal(41, store.Progress.Percent);
			Assert.Equal(OnboardPhaseStatus.Active, Assert.Single(store.Progress.Phases).Status);
			Assert.Equal(2, store.Progress.Records.Count);
		}

		[Fact]
		public async Task Progress_subscribers_get_immutable_catchup_and_updates_and_share_raw_lifetime()
		{
			OutputStore store = Store("{\"step_list\":0,\"msg\":\"Phase\"}");
			List<OnboardProgressSnapshot> snapshots = new List<OnboardProgressSnapshot>();
			IDisposable progress = store.SubscribeProgressInline(snapshots.Add);
			IDisposable raw = store.SubscribeInline(_ => { });
			OnboardProgressSnapshot initial = Assert.Single(snapshots);
			Assert.Same(store.Progress, initial);
			TaskCompletionSource idle = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			store.WhenIdle(() => idle.TrySetResult());
			store.Publish(Line("{\"bar\":100,\"step\":0}"));
			Assert.Equal(2, snapshots.Count);
			Assert.Null(initial.Percent);
			Assert.Equal(OnboardPhaseStatus.Pending, Assert.Single(initial.Phases).Status);
			Assert.Single(initial.Records);
			Assert.Equal(OnboardPhaseStatus.Completed, Assert.Single(snapshots[^1].Phases).Status);
			raw.Dispose();
			Assert.False(idle.Task.IsCompleted);
			progress.Dispose();
			await idle.Task.WaitAsync(TimeSpan.FromSeconds(5));
			store.Publish(Line("after disposal"));
			Assert.Equal(2, snapshots.Count);
		}
	}
}
