// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text.Json;
using System.Text.Json.Nodes;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the journey's shared key/value store (D-LC-9): typed round-trips through its JSON-backed storage, an unset
	/// key reading as <c>default</c> rather than throwing, last-write-wins on a repeated key (a plain overwrite, unlike
	/// the leg-type registry's duplicate-key throw), and the snapshot/seed pair the journey folder persists through.
	/// </summary>
	public class FlightPlanContextTests
	{
		[Fact]
		public void Ephemeral_values_are_readable_but_never_reconstructed_from_a_snapshot()
		{
			IFlightPlanContext context = new FlightPlanContext();
			context.Set("normal", "saved");
			context.SetEphemeral("secret", "synthetic-secret");
			Assert.Equal("synthetic-secret", context.Get<string>("secret"));
			Assert.Single(context.Snapshot());
			Assert.Null(new FlightPlanContext(context.Snapshot()).Get<string>("secret"));
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public void Ephemeral_and_durable_sets_replace_both_value_and_persistence(bool clearWithEphemeral)
		{
			IFlightPlanContext context = new FlightPlanContext();
			context.Set("key", "saved");
			context.SetEphemeral("key", "private");
			Assert.Empty(context.Snapshot());
			context.Set("key", "saved again");
			Assert.Single(context.Snapshot());
			Assert.Equal("saved again", context.Get<string>("key"));
			context.SetEphemeral("key", "private again");
			if (clearWithEphemeral)
			{
				context.SetEphemeral<string?>("key", null);
			}
			else
			{
				context.Set<string?>("key", null);
			}
			Assert.Null(context.Get<string>("key"));
			Assert.Empty(context.Snapshot());
		}

		[Fact]
		public void Nested_values_are_detached_at_seed_set_read_and_snapshot_boundaries()
		{
			JsonNode original = JsonNode.Parse("""{"connection":{"root":"D:/original"}}""")!;
			FlightPlanContext seeded = new FlightPlanContext(new Dictionary<string, JsonNode> { ["input"] = original });
			FlightPlanContext assigned = new FlightPlanContext();
			assigned.Set("input", original);
			original["connection"]!["root"] = "D:/caller-change";

			foreach (FlightPlanContext context in new[] { seeded, assigned })
			{
				JsonNode read = context.Get<JsonNode>("input")!;
				read["connection"]!["root"] = "D:/read-change";
				context.Snapshot()["input"]["connection"]!["root"] = "D:/snapshot-change";
				Assert.Equal("D:/original", context.Get<JsonNode>("input")!["connection"]!["root"]!.GetValue<string>());
			}
		}

		[Fact]
		public void Acceptance_protects_supplied_keys_and_leaves_later_output_writable()
		{
			FlightPlanContext context = new FlightPlanContext();
			context.Set("deploy.root", "D:/confirmed");
			context.Set<string?>("deploy.pin", null);
			context.SetEphemeral("credential", "synthetic-private-value");
			context.ProtectInputs();

			Assert.Throws<InvalidOperationException>(() => context.Set("deploy.root", "D:/changed"));
			Assert.Throws<InvalidOperationException>(() => context.Set<string?>("deploy.root", null));
			Assert.Throws<InvalidOperationException>(() => context.Set("deploy.pin", "changed"));
			Assert.Throws<InvalidOperationException>(() => context.SetEphemeral("credential", "changed"));
			Assert.Throws<InvalidOperationException>(() => context.SetEphemeral("deploy.root", "changed"));
			context.Set("execution.result", "first");
			context.ProtectInputs();
			context.Set("execution.result", "second");
			Assert.Equal("second", context.Get<string>("execution.result"));
		}

		[Fact]
		public void A_seeded_null_is_still_a_confirmed_input()
		{
			FlightPlanContext context = new FlightPlanContext(new Dictionary<string, JsonNode> { ["deploy.pin"] = null! });
			context.ProtectInputs();
			Assert.Throws<InvalidOperationException>(() => context.Set("deploy.pin", "later-pin"));
			Assert.Null(context.Get<string>("deploy.pin"));
		}

		[Fact]
		public void Observation_has_no_write_interface_or_ephemeral_reads_and_tracks_later_output()
		{
			FlightPlanContext context = new FlightPlanContext();
			context.SetEphemeral("credential", "synthetic-private-value");
			IReadOnlyFlightPlanContext view = context.AsReadOnly();
			Assert.False(view is IFlightPlanContext);
			Assert.Null(view.Get<string>("credential"));
			Assert.Empty(view.Snapshot());

			context.ProtectInputs();
			context.Set("output", JsonNode.Parse("""{"count":1}"""));
			view.Get<JsonNode>("output")!["count"] = 99;
			view.Snapshot()["output"]["count"] = 100;
			Assert.Equal(1, view.Get<JsonNode>("output")!["count"]!.GetValue<int>());
			context.Set("output", JsonNode.Parse("""{"count":2}"""));
			Assert.Equal(2, view.Get<JsonNode>("output")!["count"]!.GetValue<int>());
		}

		/// <summary>A composite value with value equality — stands in for whatever shape a leg chooses to store.</summary>
		record Connection(string? Port, string? User, string? Client, string? Root);

		[Fact]
		public void Set_then_get_round_trips_a_string_and_an_int()
		{
			IFlightPlanContext context = new FlightPlanContext();

			context.Set("deploy.root", "D:/ws");
			context.Set("deploy.changelist", 12345);

			Assert.Equal("D:/ws", context.Get<string>("deploy.root"));
			Assert.Equal(12345, context.Get<int>("deploy.changelist"));
		}

		[Fact]
		public void Get_on_a_missing_key_returns_default_and_does_not_throw()
		{
			IFlightPlanContext context = new FlightPlanContext();

			Assert.Null(context.Get<string>("never.set"));
			Assert.Equal(0, context.Get<int>("never.set"));
			Assert.Null(context.Get<int?>("never.set"));
		}

		[Fact]
		public void A_second_set_on_the_same_key_overwrites()
		{
			FlightPlanContext context = new FlightPlanContext();

			context.Set("deploy.root", "D:/first");
			context.Set("deploy.root", "D:/second");

			// Plain key overwrite by design — last write wins, no duplicate-key throw.
			Assert.Equal("D:/second", context.Get<string>("deploy.root"));
			Assert.Single(context.Snapshot());
		}

		[Fact]
		public void A_null_value_clears_the_key()
		{
			FlightPlanContext context = new FlightPlanContext();
			context.Set("deploy.client", "ws-client");

			context.Set<string?>("deploy.client", null);

			Assert.Null(context.Get<string>("deploy.client"));
			Assert.Empty(context.Snapshot());
		}

		[Fact]
		public void A_null_valued_seed_entry_reads_as_default()
		{
			// {"key": null} is valid JSON and survives deserialization as a null-valued dictionary entry, so the store
			// has to strip it on the way in exactly as Set does — otherwise a non-nullable Get would throw here.
			IReadOnlyDictionary<string, JsonNode> seed =
				JsonSerializer.Deserialize<Dictionary<string, JsonNode>>("{\"deploy.changelist\":null}", UnrealOnboardJson.Options)!;

			FlightPlanContext context = new FlightPlanContext(seed);

			Assert.Equal(0, context.Get<int>("deploy.changelist"));
			Assert.Null(context.Get<string>("deploy.changelist"));
			Assert.Empty(context.Snapshot());
		}

		[Fact]
		public void A_null_valued_seed_entry_supplied_directly_reads_as_default()
		{
			Dictionary<string, JsonNode> seed = new Dictionary<string, JsonNode> { ["deploy.changelist"] = null! };

			FlightPlanContext context = new FlightPlanContext(seed);

			Assert.Equal(0, context.Get<int>("deploy.changelist"));
			Assert.Empty(context.Snapshot());
		}

		[Fact]
		public void Contents_survive_a_snapshot_through_json_and_back_into_a_seeded_context()
		{
			FlightPlanContext original = new FlightPlanContext();
			original.Set("deploy.root", "D:/ws");
			original.Set("deploy.changelist", 12345);
			original.Set("deploy.connection", new Connection("ssl:host:1666", "buildmachine", "ws-client", "D:/ws"));

			// The snapshot is what the journey folder persists; seeding from the deserialized form is how a
			// reconstructed journey gets its context back.
			string json = JsonSerializer.Serialize(original.Snapshot(), UnrealOnboardJson.Options);
			IReadOnlyDictionary<string, JsonNode> restored =
				JsonSerializer.Deserialize<Dictionary<string, JsonNode>>(json, UnrealOnboardJson.Options)!;

			IFlightPlanContext seeded = new FlightPlanContext(restored);

			Assert.Equal("D:/ws", seeded.Get<string>("deploy.root"));
			Assert.Equal(12345, seeded.Get<int>("deploy.changelist"));
			Assert.Equal(
				new Connection("ssl:host:1666", "buildmachine", "ws-client", "D:/ws"),
				seeded.Get<Connection>("deploy.connection"));
		}

		[Fact]
		public void A_seeded_context_is_a_copy_of_the_seed()
		{
			Dictionary<string, JsonNode> seed = new Dictionary<string, JsonNode> { ["deploy.root"] = JsonValue.Create("D:/ws")! };
			FlightPlanContext context = new FlightPlanContext(seed);

			context.Set("deploy.user", "buildmachine");

			Assert.Single(seed);
			Assert.Equal(2, context.Snapshot().Count);
		}
	}
}
