// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Immutable;

namespace UnrealToolbox.Plugins.UnrealOnboard
{
	/// <summary>Reduces the append-only protocol records on the journey's existing UI-thread flush.</summary>
	sealed class JourneyBarstacks
	{
		readonly Dictionary<int, JourneyBarstackViewModel> _bars = new Dictionary<int, JourneyBarstackViewModel>();
		int _processed;

		public bool Apply(OnboardProgressSnapshot snapshot)
		{
			bool changed = false;
			for (; _processed < snapshot.Records.Count; _processed++)
			{
				switch (snapshot.Records[_processed])
				{
					case OnboardBarstackDefined definition when !_bars.ContainsKey(definition.BarstackId):
						_bars.Add(definition.BarstackId, new JourneyBarstackViewModel(definition, null,
							Enumerable.Repeat(0.0, definition.Categories.Length).ToImmutableArray()));
						changed = true;
						break;
					case OnboardBarstackUpdated update when _bars.TryGetValue(update.BarstackId, out JourneyBarstackViewModel? bar):
						// Reject the whole update so malformed counters cannot partially overwrite the last valid display.
						if (update.Name == bar.Name && update.Values.Length == bar.Definition.Categories.Length
							&& update.Values.All(value => Double.IsFinite(value) && value >= 0)
							&& Double.IsFinite(update.Values.Sum()))
						{
							_bars[update.BarstackId] = new JourneyBarstackViewModel(bar.Definition, bar.Label, update.Values);
							changed = true;
						}
						break;
					case OnboardBarstackLabeled label when _bars.TryGetValue(label.BarstackId, out JourneyBarstackViewModel? bar):
						if (label.Name == bar.Name)
						{
							_bars[label.BarstackId] = new JourneyBarstackViewModel(bar.Definition, label.Label, bar.Values);
							changed = true;
						}
						break;
				}
			}
			return changed;
		}

		public IReadOnlyList<JourneyBarstackViewModel> ForPhase(int phaseId) => _bars.Values
			.Where(bar => bar.Definition.StepId == phaseId).OrderBy(bar => bar.Definition.LineIndex).ToArray();
	}

	sealed class JourneyBarstackViewModel
	{
		public JourneyBarstackViewModel(OnboardBarstackDefined definition, string? label, ImmutableArray<double> values)
		{
			Definition = definition;
			Label = label;
			Values = values;
			IsDiskSpace = definition.Categories.Any(category => category is "Used" or "Workspace" or "Needed" or "Free");
			Total = definition.Categories.Select((category, index) => category == "Removed" ? 0 : values[index]).Sum();
			Segments = definition.Categories.Select((category, index) => new JourneyBarstackSegment(
				category, values[index], Total > 0 ? values[index] / Total : 0, FormatValue(values[index])))
				.Where(segment => segment.Label != "Removed").ToArray();
			double remaining = Segments.Where(segment => segment.Label == "Remaining").Sum(segment => segment.Value);
			CompletedFraction = Total > 0 ? Math.Clamp((Total - remaining) / Total, 0, 1) : 0;
			CompletionText = IsDiskSpace ? "" : remaining > 0 && CompletedFraction > 0.99
				? ">99% complete" : $"{CompletedFraction * 100:0}% complete";
		}

		internal OnboardBarstackDefined Definition { get; }
		internal ImmutableArray<double> Values { get; }
		public int Id => Definition.BarstackId;
		public string Name => Definition.Name;
		public string? Label { get; }
		public double Total { get; }
		public double CompletedFraction { get; }
		public bool IsDiskSpace { get; }
		public bool HasValues => Total >= 1;
		public string TotalText => FormatValue(Total);
		public string HeadingText => IsDiskSpace && !String.IsNullOrEmpty(Label) ? Label : TotalText;
		public string TooltipText => String.Join(Environment.NewLine, new[] { Label ?? TotalText }.Concat(Segments.Select(segment => segment.Detail)));
		public string CompletionText { get; }
		public IReadOnlyList<JourneyBarstackSegment> Segments { get; }

		string FormatValue(double value) => Name == "Bytes" && value < Int64.MaxValue
			? ByteSize.Format((long)value) : $"{value:N0} {Name}";
	}

	sealed record JourneyBarstackSegment(string Label, double Value, double Fraction, string ValueText)
	{
		public bool HasValue => Value > 0;
		public string PercentText => Fraction is > 0 and < 0.01 ? "<1%"
			: Fraction is > 0.99 and < 1 ? ">99%" : $"{Fraction * 100:0.##}%";
		public string Detail => $"{Label}: {ValueText} ({PercentText})";
	}
}
