// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using System.Text.Json.Nodes;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>Detached reads of a journey's confirmed input and inter-leg output.</summary>
interface IReadOnlyFlightPlanContext
{
	/// <summary>The value under <paramref name="key"/>, or <c>default</c> when the key is unset.</summary>
	T? Get<T>(string key);

	/// <summary>The persisted nonsecret contents, with independent copies of every value.</summary>
	IReadOnlyDictionary<string, JsonNode> Snapshot();
}

/// <summary>
/// The runner's shared store for confirmed input and inter-leg output. Confirmed input keys are protected at acceptance.
/// The journey directory and travel package reach a leg as separate execution parameters.
/// </summary>
interface IFlightPlanContext : IReadOnlyFlightPlanContext
{
	/// <summary>Stores a value unless its key was protected at acceptance.</summary>
	void Set<T>(string key, T value);

	/// <summary>Stores a value for this run without including it in persisted snapshots or observation.</summary>
	void SetEphemeral<T>(string key, T value);
}

/// <summary>
/// A thread-safe JSON store. Null clears a value but still records that an input was explicitly supplied.
/// Snapshots and observation exclude ephemeral values.
/// </summary>
sealed class FlightPlanContext : IFlightPlanContext
{
	readonly object _gate = new object();
	readonly Dictionary<string, JsonNode> _values;
	readonly HashSet<string> _ephemeralKeys = new HashSet<string>(StringComparer.Ordinal);
	readonly HashSet<string> _inputKeys = new HashSet<string>(StringComparer.Ordinal);
	bool _inputsProtected;

	public FlightPlanContext()
		: this(new Dictionary<string, JsonNode>())
	{
	}

	/// <summary>Copies persisted values, retaining explicitly null keys for input protection.</summary>
	public FlightPlanContext(IReadOnlyDictionary<string, JsonNode> values)
	{
		_values = values.Where(pair => pair.Value != null).ToDictionary(pair => pair.Key, pair => pair.Value.DeepClone(), StringComparer.Ordinal);
		_inputKeys.UnionWith(values.Keys);
	}

	/// <summary>Copies owned state without losing ephemeral values or explicitly unset input keys.</summary>
	internal FlightPlanContext Copy()
	{
		lock (_gate)
		{
			FlightPlanContext copy = new FlightPlanContext(_values);
			copy._ephemeralKeys.UnionWith(_ephemeralKeys);
			copy._inputKeys.Clear();
			copy._inputKeys.UnionWith(_inputKeys);
			copy._inputsProtected = _inputsProtected;
			return copy;
		}
	}

	/// <summary>Execution-only values are no longer needed after accepted work finishes or is cancelled in the queue.</summary>
	internal void ClearEphemeral()
	{
		lock (_gate)
		{
			foreach (string key in _ephemeralKeys)
			{
				_values.Remove(key);
			}
			_ephemeralKeys.Clear();
		}
	}

	/// <summary>Protects all keys supplied before acceptance, including inputs explicitly set to null.</summary>
	public void ProtectInputs()
	{
		lock (_gate)
		{
			_inputsProtected = true;
		}
	}

	/// <summary>A live observation view that exposes no writes or ephemeral values.</summary>
	public IReadOnlyFlightPlanContext AsReadOnly() => new ReadOnlyContext(this);

	public T? Get<T>(string key) => Read<T>(key, includeEphemeral: true);

	T? Read<T>(string key, bool includeEphemeral)
	{
		lock (_gate)
		{
			return (includeEphemeral || !_ephemeralKeys.Contains(key)) && _values.TryGetValue(key, out JsonNode? node)
				? node.DeepClone().Deserialize<T>(UnrealOnboardJson.Options) : default;
		}
	}

	public void Set<T>(string key, T value) => Store(key, value, ephemeral: false);

	public void SetEphemeral<T>(string key, T value) => Store(key, value, ephemeral: true);

	void Store<T>(string key, T value, bool ephemeral)
	{
		lock (_gate)
		{
			if (_inputsProtected && _inputKeys.Contains(key))
			{
				throw new InvalidOperationException($"Confirmed input '{key}' cannot be changed after acceptance.");
			}
			JsonNode? node = JsonSerializer.SerializeToNode(value, UnrealOnboardJson.Options);
			if (!_inputsProtected)
			{
				_inputKeys.Add(key);
			}
			_ephemeralKeys.Remove(key);
			if (node != null && ephemeral)
			{
				_ephemeralKeys.Add(key);
			}
			if (node == null)
			{
				_values.Remove(key);
			}
			else
			{
				_values[key] = node;
			}
		}
	}

	/// <inheritdoc/>
	public IReadOnlyDictionary<string, JsonNode> Snapshot()
	{
		lock (_gate)
		{
			return _values.Where(pair => !_ephemeralKeys.Contains(pair.Key)).ToDictionary(pair => pair.Key, pair => pair.Value.DeepClone(), StringComparer.Ordinal);
		}
	}

	sealed class ReadOnlyContext : IReadOnlyFlightPlanContext
	{
		readonly FlightPlanContext _owner;

		public ReadOnlyContext(FlightPlanContext owner) => _owner = owner;
		public T? Get<T>(string key) => _owner.Read<T>(key, includeEphemeral: false);
		public IReadOnlyDictionary<string, JsonNode> Snapshot() => _owner.Snapshot();
	}
}
