// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Immutable;
using System.Text.Json;

namespace UnrealToolbox.Plugins.UnrealOnboard
{
	/// <summary>A phase's reported progress, independent of the journey's process outcome.</summary>
	enum OnboardPhaseStatus
	{
		Pending,
		Active,
		Completed,
		Failed,
	}

	sealed record OnboardPhase(int Id, string Label, OnboardPhaseStatus Status, string? FailureMessage = null, string? AttentionMessage = null);

	/// <summary>LineIndex addresses the unchanged raw line in OutputStore.Snapshot.</summary>
	abstract record OnboardProgressRecord(int LineIndex);
	sealed record OnboardPhaseDefined(int LineIndex, int StepId, string Label) : OnboardProgressRecord(LineIndex);
	sealed record OnboardProgressUpdated(int LineIndex, double Percent, int? StepId) : OnboardProgressRecord(LineIndex);
	sealed record OnboardPhaseFailed(int LineIndex, int StepId, string Message) : OnboardProgressRecord(LineIndex);
	sealed record OnboardFinished(int LineIndex) : OnboardProgressRecord(LineIndex);
	sealed record OnboardBarstackDefined(int LineIndex, int BarstackId, int StepId, string Name, ImmutableArray<string> Categories) : OnboardProgressRecord(LineIndex);
	sealed record OnboardBarstackUpdated(int LineIndex, int BarstackId, string Name, ImmutableArray<double> Values) : OnboardProgressRecord(LineIndex);
	sealed record OnboardBarstackLabeled(int LineIndex, int BarstackId, string Name, string Label, double Value) : OnboardProgressRecord(LineIndex);
	sealed record OnboardAttentionRaised(int LineIndex, int StepId, string Message) : OnboardProgressRecord(LineIndex);
	sealed record OnboardAttentionCleared(int LineIndex, int StepId, string? Message) : OnboardProgressRecord(LineIndex);

	/// <summary>Phases follow definition order. Records are append-only and include barstack and attention events.</summary>
	sealed record OnboardProgressSnapshot(ImmutableList<OnboardPhase> Phases, double? Percent, ImmutableList<OnboardProgressRecord> Records);

	/// <summary>Owned and serialized by OutputStore. Live lines and replay use the same reducer.</summary>
	sealed class OnboardProgress
	{
		public OnboardProgressSnapshot Snapshot { get; private set; } = new OnboardProgressSnapshot(
			ImmutableList<OnboardPhase>.Empty, null, ImmutableList<OnboardProgressRecord>.Empty);

		public void Append(OutputLine line, int lineIndex)
		{
			OnboardProgressRecord? record = Parse(line.Text, lineIndex);
			if (record == null)
			{
				return;
			}

			ImmutableList<OnboardPhase> phases = Snapshot.Phases;
			double? percent = Snapshot.Percent;
			switch (record)
			{
				case OnboardPhaseDefined defined:
					if (phases.FindIndex(phase => phase.Id == defined.StepId) < 0)
					{
						phases = phases.Add(new OnboardPhase(defined.StepId, defined.Label, OnboardPhaseStatus.Pending));
					}
					break;
				case OnboardProgressUpdated updated:
					percent = updated.Percent;
					int current = phases.FindIndex(phase => phase.Id == updated.StepId);
					for (int index = 0; index <= current; index++)
					{
						OnboardPhaseStatus status = index < current || updated.Percent == 100
							? OnboardPhaseStatus.Completed : OnboardPhaseStatus.Active;
						phases = Advance(phases, index, status);
					}
					break;
				case OnboardPhaseFailed failed:
					int failedIndex = phases.FindIndex(phase => phase.Id == failed.StepId);
					if (failedIndex >= 0)
					{
						phases = phases.SetItem(failedIndex, phases[failedIndex] with { Status = OnboardPhaseStatus.Failed, FailureMessage = failed.Message });
					}
					break;
				case OnboardAttentionRaised raised:
					int attentionIndex = phases.FindIndex(phase => phase.Id == raised.StepId);
					if (attentionIndex >= 0)
					{
						phases = phases.SetItem(attentionIndex, phases[attentionIndex] with { AttentionMessage = raised.Message });
					}
					break;
				case OnboardAttentionCleared cleared:
					int clearedIndex = phases.FindIndex(phase => phase.Id == cleared.StepId);
					if (clearedIndex >= 0 && phases[clearedIndex].AttentionMessage != null)
					{
						OnboardPhase phase = phases[clearedIndex];
						phases = phases.SetItem(clearedIndex, phase with
						{
							AttentionMessage = null,
							Status = phase.Status == OnboardPhaseStatus.Active ? OnboardPhaseStatus.Pending : phase.Status,
						});
					}
					break;
				case OnboardFinished:
					percent = 100;
					for (int index = 0; index < phases.Count; index++)
					{
						phases = Advance(phases, index, OnboardPhaseStatus.Completed);
					}
					break;
			}
			Snapshot = new OnboardProgressSnapshot(phases, percent, Snapshot.Records.Add(record));
		}

		static ImmutableList<OnboardPhase> Advance(ImmutableList<OnboardPhase> phases, int index, OnboardPhaseStatus status)
		{
			OnboardPhase phase = phases[index];
			// Completion and reported failure survive subsequent progress records.
			return phase.Status is OnboardPhaseStatus.Completed or OnboardPhaseStatus.Failed
				? phases : phases.SetItem(index, phase with { Status = status });
		}

		static OnboardProgressRecord? Parse(string text, int lineIndex)
		{
			// The deploy protocol also permits a timestamp before the JSON object.
			int start = text.IndexOf('{', StringComparison.Ordinal);
			if (start < 0)
			{
				return null;
			}
			try
			{
				using JsonDocument document = JsonDocument.Parse(text.AsMemory(start));
				JsonElement value = document.RootElement;
				if (value.ValueKind != JsonValueKind.Object)
				{
					return null;
				}
				if (TryId(value, "step_list", out int defined) && TryString(value, "msg", out string label))
				{
					return new OnboardPhaseDefined(lineIndex, defined, label);
				}
				if (TryNumber(value, "bar", out double percent) && percent >= 0 && percent <= 100)
				{
					int? step = null;
					if (value.TryGetProperty("step", out _))
					{
						if (!TryId(value, "step", out int stepId))
						{
							return null;
						}
						step = stepId;
					}
					return new OnboardProgressUpdated(lineIndex, percent, step);
				}
				if (TryId(value, "step_failed", out int failed) && TryString(value, "msg", out string failure))
				{
					return new OnboardPhaseFailed(lineIndex, failed, failure);
				}
				if (TryNumber(value, "finished", out _))
				{
					return new OnboardFinished(lineIndex);
				}
				if (TryId(value, "step_barstack", out int barstack) && TryId(value, "list_idx", out int parent)
					&& TryString(value, "name", out string name) && TryStrings(value, "categories", out ImmutableArray<string> categories))
				{
					return new OnboardBarstackDefined(lineIndex, barstack, parent, name, categories);
				}
				if (TryId(value, "barstack", out int updated) && TryString(value, "name", out string updatedName)
					&& TryNumbers(value, "values", out ImmutableArray<double> values))
				{
					return new OnboardBarstackUpdated(lineIndex, updated, updatedName, values);
				}
				if (TryId(value, "label_barstack", out int labeled) && TryString(value, "name", out string labeledName)
					&& TryString(value, "label", out string barstackLabel) && TryNumber(value, "value", out double amount))
				{
					return new OnboardBarstackLabeled(lineIndex, labeled, labeledName, barstackLabel, amount);
				}
				if (TryId(value, "step_flashing", out int flashing) && TryString(value, "msg", out string attention))
				{
					return new OnboardAttentionRaised(lineIndex, flashing, attention);
				}
				if (TryId(value, "step_clear", out int cleared))
				{
					return new OnboardAttentionCleared(lineIndex, cleared, TryString(value, "msg", out string message) ? message : null);
				}
			}
			catch (JsonException)
			{
				// Malformed lines remain available in the raw store and do not affect later records.
			}
			return null;
		}

		static bool TryId(JsonElement value, string key, out int id)
		{
			id = 0;
			return value.TryGetProperty(key, out JsonElement property) && property.ValueKind == JsonValueKind.Number
				&& property.TryGetInt32(out id) && id >= 0;
		}

		static bool TryString(JsonElement value, string key, out string text)
		{
			text = String.Empty;
			if (!value.TryGetProperty(key, out JsonElement property) || property.ValueKind != JsonValueKind.String)
			{
				return false;
			}
			text = property.GetString()!;
			return true;
		}

		static bool TryNumber(JsonElement value, string key, out double number)
		{
			number = 0;
			return value.TryGetProperty(key, out JsonElement property) && property.ValueKind == JsonValueKind.Number
				&& property.TryGetDouble(out number) && Double.IsFinite(number);
		}

		static bool TryStrings(JsonElement value, string key, out ImmutableArray<string> strings)
		{
			strings = ImmutableArray<string>.Empty;
			if (!value.TryGetProperty(key, out JsonElement array) || array.ValueKind != JsonValueKind.Array)
			{
				return false;
			}
			ImmutableArray<string>.Builder builder = ImmutableArray.CreateBuilder<string>(array.GetArrayLength());
			foreach (JsonElement item in array.EnumerateArray())
			{
				if (item.ValueKind != JsonValueKind.String)
				{
					return false;
				}
				builder.Add(item.GetString()!);
			}
			strings = builder.MoveToImmutable();
			return true;
		}

		static bool TryNumbers(JsonElement value, string key, out ImmutableArray<double> numbers)
		{
			numbers = ImmutableArray<double>.Empty;
			if (!value.TryGetProperty(key, out JsonElement array) || array.ValueKind != JsonValueKind.Array)
			{
				return false;
			}
			ImmutableArray<double>.Builder builder = ImmutableArray.CreateBuilder<double>(array.GetArrayLength());
			foreach (JsonElement item in array.EnumerateArray())
			{
				if (item.ValueKind != JsonValueKind.Number || !item.TryGetDouble(out double number) || !Double.IsFinite(number))
				{
					return false;
				}
				builder.Add(number);
			}
			numbers = builder.MoveToImmutable();
			return true;
		}
	}
}
