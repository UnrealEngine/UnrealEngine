// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.Metrics;

namespace HordeServer.Tests;

/// <summary>
/// A single measurement captured by <see cref="MetricRecorder"/>
/// </summary>
/// <param name="Name">Instrument name</param>
/// <param name="Value">Measured value</param>
/// <param name="Tags">Tags attached to the measurement</param>
public sealed record RecordedMeasurement(string Name, double Value, IReadOnlyDictionary<string, object?> Tags)
{
	/// <summary>
	/// Gets the value of a tag as a string, or null if the tag is not present
	/// </summary>
	public string? GetTag(string name) => Tags.TryGetValue(name, out object? value) ? value?.ToString() : null;
}

/// <summary>
/// Captures measurements from instruments on a specific meter, for asserting on metrics in tests
/// </summary>
public sealed class MetricRecorder : IDisposable
{
	readonly MeterListener _listener = new MeterListener();
	readonly List<RecordedMeasurement> _measurements = new List<RecordedMeasurement>();

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="meter">Meter whose instruments should be recorded</param>
	/// <param name="namePrefix">Only record instruments whose name starts with this prefix</param>
	public MetricRecorder(Meter meter, string namePrefix = "")
	{
		_listener.InstrumentPublished = (instrument, listener) =>
		{
			if (instrument.Meter == meter && instrument.Name.StartsWith(namePrefix, StringComparison.Ordinal))
			{
				listener.EnableMeasurementEvents(instrument);
			}
		};
		_listener.SetMeasurementEventCallback<int>((instrument, value, tags, state) => Add(instrument, value, tags));
		_listener.SetMeasurementEventCallback<long>((instrument, value, tags, state) => Add(instrument, value, tags));
		_listener.SetMeasurementEventCallback<double>((instrument, value, tags, state) => Add(instrument, value, tags));
		_listener.Start();
	}

	void Add(Instrument instrument, double value, ReadOnlySpan<KeyValuePair<string, object?>> tags)
	{
		Dictionary<string, object?> tagDictionary = new Dictionary<string, object?>(StringComparer.Ordinal);
		foreach (KeyValuePair<string, object?> tag in tags)
		{
			tagDictionary[tag.Key] = tag.Value;
		}

		lock (_measurements)
		{
			_measurements.Add(new RecordedMeasurement(instrument.Name, value, tagDictionary));
		}
	}

	/// <summary>
	/// Polls observable instruments so their current values are recorded
	/// </summary>
	public void RecordObservableInstruments() => _listener.RecordObservableInstruments();

	/// <summary>
	/// Gets all measurements recorded for the given instrument
	/// </summary>
	public IReadOnlyList<RecordedMeasurement> Get(string name)
	{
		lock (_measurements)
		{
			return _measurements.Where(x => x.Name.Equals(name, StringComparison.Ordinal)).ToList();
		}
	}

	/// <inheritdoc/>
	public void Dispose() => _listener.Dispose();
}
