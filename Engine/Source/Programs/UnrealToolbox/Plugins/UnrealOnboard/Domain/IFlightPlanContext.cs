// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json;
using System.Text.Json.Nodes;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A journey's shared, mutable key/value store — the carrier for the user's flight-plan input (seeded at confirm) and
/// for inter-leg data flow (a leg writes keys a later, dependent leg reads). Deliberately generic: a leg reads exactly
/// the keys it declares it needs, and nothing here validates key names or value types (D-LC-9).
/// <para>
/// It never carries the journey directory or the travel package — those reach a leg as plain execution parameters from
/// the runner, which already holds both.
/// </para>
/// </summary>
interface IFlightPlanContext
{
	/// <summary>The value under <paramref name="key"/>, or <c>default</c> when the key is unset.</summary>
	T? Get<T>(string key);

	/// <summary>Stores <paramref name="value"/> under <paramref name="key"/>, replacing any value already there.</summary>
	void Set<T>(string key, T value);

	/// <summary>Stores a value for this run without including it in persisted snapshots.</summary>
	void SetEphemeral<T>(string key, T value);

	/// <summary>The store's current contents, copied — the shape the journey folder persists (D-A-17).</summary>
	IReadOnlyDictionary<string, JsonNode> Snapshot();
}

/// <summary>
/// The in-memory <see cref="IFlightPlanContext"/>, values held as <see cref="JsonNode"/>s so the store is already the
/// JSON object the journey folder persists: <see cref="Snapshot"/> excludes ephemeral values, and the seeding
/// constructor reads a persisted snapshot back in.
/// <para>
/// The store never holds a null node — a null value clears its key, whether it arrives through <c>Set</c> or in the
/// seed (<c>{"key": null}</c> is legal JSON that deserializes to a null-valued entry). A nulled key therefore reads
/// back as <c>default</c>, exactly like a key that was never set.
/// </para>
/// </summary>
sealed class FlightPlanContext : IFlightPlanContext
{
	readonly Dictionary<string, JsonNode> _values;
	readonly HashSet<string> _ephemeralKeys = new HashSet<string>();

	public FlightPlanContext()
		: this(new Dictionary<string, JsonNode>())
	{
	}

	/// <summary>Seeds the store with an existing set of values (a persisted snapshot), copied, minus any null-valued
	/// entry — <see cref="Get{T}"/> cannot read a JSON null as a value type.</summary>
	public FlightPlanContext(IReadOnlyDictionary<string, JsonNode> values)
	{
		_values = values.Where(pair => pair.Value != null).ToDictionary(pair => pair.Key, pair => pair.Value);
	}

	public T? Get<T>(string key)
		=> _values.TryGetValue(key, out JsonNode? node) ? node.Deserialize<T>(UnrealOnboardJson.Options) : default;

	public void Set<T>(string key, T value) => Store(key, value, ephemeral: false);

	public void SetEphemeral<T>(string key, T value) => Store(key, value, ephemeral: true);

	void Store<T>(string key, T value, bool ephemeral)
	{
		JsonNode? node = JsonSerializer.SerializeToNode(value, UnrealOnboardJson.Options);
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

	/// <inheritdoc/>
	public IReadOnlyDictionary<string, JsonNode> Snapshot() => _values.Where(pair => !_ephemeralKeys.Contains(pair.Key)).ToDictionary(pair => pair.Key, pair => pair.Value);
}
