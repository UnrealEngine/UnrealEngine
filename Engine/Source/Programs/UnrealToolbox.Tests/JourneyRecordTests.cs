// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the <see cref="JourneyRecord"/> serialization seam: metadata + the package identifier round-trip via the
	/// shared <c>JsonStringEnumConverter</c> options while the package presentation (label/facets) stays out of the
	/// record (it comes from parsing travel-package.json); <see cref="JourneyRecord.EndedAt"/> is absent while running
	/// and round-trips when set; the flight-plan context round-trips key-for-key, flat, under the keys the leg that seeded
	/// it used — with an unset field contributing no key at all — and the journey's legs are not serialized (the package
	/// declares them, D-LC-9).
	/// </summary>
	public class JourneyRecordTests
	{
		sealed class FakeWorkspaceProvider : IP4WorkspaceProvider
		{
			public Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceValidation(null));

			public Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceList(Array.Empty<P4Workspace>(), port, user));
		}

		/// <summary>A Perforce environment with exactly the variables a test declares; anything else reads as unset.</summary>
		sealed class FakePerforceEnvironment : IPerforceEnvironment
		{
			readonly Dictionary<string, string> _variables;

			public FakePerforceEnvironment(Dictionary<string, string>? variables = null)
				=> _variables = new Dictionary<string, string>(variables ?? new Dictionary<string, string>(), StringComparer.OrdinalIgnoreCase);

			public string? GetValue(string name) => _variables.TryGetValue(name, out string? value) ? value : null;
			public IReadOnlyDictionary<string, string> GetAllVariables() => _variables;
		}

		/// <summary>Execution-side dependencies the form half never touches — a call here is a test failure by itself.</summary>
		sealed class UnusedHordeToolService : IHordeToolService
		{
			public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct) => throw new NotSupportedException();

			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct) => throw new NotSupportedException();

			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
		}

		sealed class UnusedProcessRunner : IProcessRunner
		{
			public void Start(ILaunchBlock launch) => throw new NotSupportedException();

			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => throw new NotSupportedException();
		}

		// The real deploy leg is the record's real flight-plan source: its SeedContext is what fills the store the record
		// persists, so the round-trip is asserted against the keys a genuine confirm produces.
		static DeployLeg DeployLegWith(string? port, string? user, string? client, string? root)
		{
			JsonConfig<UnrealOnboardSettings> store = new JsonConfig<UnrealOnboardSettings>(
				new FileReference(Path.Combine(Path.GetTempPath(), $"uc-journey-{Guid.NewGuid():N}.json")));
			Dictionary<string, string> variables = new Dictionary<string, string>();
			if (port != null)
			{
				variables["P4PORT"] = port;
			}
			if (user != null)
			{
				variables["P4USER"] = user;
			}
			if (client != null)
			{
				variables["P4CLIENT"] = client;
			}

			return new DeployLeg(
				new FakeWorkspaceProvider(),
				store,
				new FakePerforceEnvironment(variables),
				new UnusedHordeToolService(),
				new UnusedProcessRunner(),
				NullLogger<DeployLeg>.Instance)
			{
				Root = root,
			};
		}

		// The flight plan's own freeze (FlightPlanViewModel.Confirm): one store, each section seeding its confirmed input.
		static IReadOnlyDictionary<string, JsonNode> Seed(ILeg leg)
		{
			FlightPlanContext context = new FlightPlanContext();
			leg.SeedContext(context);
			return context.Snapshot();
		}

		static JourneyRecord Build(IReadOnlyDictionary<string, JsonNode> flightPlan)
			=> new JourneyRecord
			{
				Id = "journey-1",
				DisplayName = "Deploy Fortnite Main",
				PackageIdentifier = "pkg-1",
				CreatedAt = new DateTimeOffset(2026, 7, 23, 10, 0, 0, TimeSpan.Zero),
				Status = JourneyState.Completed,
				FlightPlan = flightPlan,
			};

		static JourneyRecord RoundTrip(JourneyRecord record)
			=> JsonSerializer.Deserialize<JourneyRecord>(JsonSerializer.Serialize(record, UnrealOnboardJson.Options), UnrealOnboardJson.Options)!;

		[Fact]
		public void Metadata_and_package_identifier_round_trip_without_presentation()
		{
			JourneyRecord record = Build(Seed(DeployLegWith("ssl:host:1666", "buildmachine", "ws-client", "D:/ws")));
			string json = JsonSerializer.Serialize(record, UnrealOnboardJson.Options);
			JourneyRecord restored = JsonSerializer.Deserialize<JourneyRecord>(json, UnrealOnboardJson.Options)!;

			Assert.Equal("journey-1", restored.Id);
			Assert.Equal("Deploy Fortnite Main", restored.DisplayName);
			Assert.Equal(new DateTimeOffset(2026, 7, 23, 10, 0, 0, TimeSpan.Zero), restored.CreatedAt);
			Assert.Equal(JourneyState.Completed, restored.Status);

			// journey.json carries only the package identifier (the key to re-parse travel-package.json), not the
			// presentation block (label/facets) that parse provides.
			Assert.Equal("pkg-1", restored.PackageIdentifier);
			Assert.DoesNotContain("\"package\"", json, StringComparison.Ordinal);
			Assert.DoesNotContain("\"facets\"", json, StringComparison.Ordinal);
		}

		[Fact]
		public void EndedAt_is_absent_while_running_and_round_trips_when_set()
		{
			IReadOnlyDictionary<string, JsonNode> flightPlan = Seed(DeployLegWith(null, null, null, "D:/ws"));

			// Running: EndedAt null -> absent key (WhenWritingNull), and round-trips back to null.
			JourneyRecord running = Build(flightPlan) with { Status = JourneyState.Running, EndedAt = null };
			string runningJson = JsonSerializer.Serialize(running, UnrealOnboardJson.Options);
			Assert.DoesNotContain("\"endedAt\"", runningJson, StringComparison.Ordinal);
			Assert.Null(JsonSerializer.Deserialize<JourneyRecord>(runningJson, UnrealOnboardJson.Options)!.EndedAt);

			// Terminal: EndedAt set -> round-trips.
			DateTimeOffset ended = new DateTimeOffset(2026, 7, 23, 11, 30, 0, TimeSpan.Zero);
			Assert.Equal(ended, RoundTrip(Build(flightPlan) with { EndedAt = ended }).EndedAt);
		}

		[Fact]
		public void Status_serializes_by_name()
		{
			string json = JsonSerializer.Serialize(Build(Seed(DeployLegWith(null, null, null, "D:/ws"))), UnrealOnboardJson.Options);

			// Enum serializes by name (the shared JsonStringEnumConverter), not as its numeric value.
			using JsonDocument document = JsonDocument.Parse(json);
			JsonElement status = document.RootElement.GetProperty("status");
			Assert.Equal(JsonValueKind.String, status.ValueKind);
			Assert.Equal("Completed", status.GetString());
		}

		[Fact]
		public void The_flight_plan_context_round_trips_key_for_key()
		{
			JourneyRecord restored = RoundTrip(Build(Seed(DeployLegWith("ssl:host:1666", "buildmachine", "ws-client", "D:/ws"))));

			// The store is persisted flat, under the leg type's own key names — no per-leg section wraps them, and the
			// shared options set no DictionaryKeyPolicy, so a key survives verbatim rather than being camelCased.
			Assert.Equal(
				new[] { DeployLeg.ClientKey, DeployLeg.PortKey, DeployLeg.RootKey, DeployLeg.UserKey, "deploy.tool.id" },
				restored.FlightPlan.Keys.OrderBy(key => key, StringComparer.Ordinal));

			// And it reads back as a context, not merely as JSON: the persisted snapshot seeds an IFlightPlanContext whose
			// Get<T> returns what the leg confirmed.
			IFlightPlanContext context = new FlightPlanContext(restored.FlightPlan);
			Assert.Equal("ssl:host:1666", context.Get<string>(DeployLeg.PortKey));
			Assert.Equal("buildmachine", context.Get<string>(DeployLeg.UserKey));
			Assert.Equal("ws-client", context.Get<string>(DeployLeg.ClientKey));
			Assert.Equal("D:/ws", context.Get<string>(DeployLeg.RootKey));
		}

		[Fact]
		public void The_journeys_legs_are_not_serialized()
		{
			string json = JsonSerializer.Serialize(Build(Seed(DeployLegWith("ssl:host:1666", "buildmachine", "ws-client", "D:/ws"))), UnrealOnboardJson.Options);

			// journey.json holds the flight-plan context and nothing of the journey's legs: a package declares its own leg
			// set, so the folder's travel-package.json already carries it (D-LC-9).
			Assert.DoesNotContain("\"legs\"", json, StringComparison.Ordinal);
			Assert.DoesNotContain("dependsOn", json, StringComparison.Ordinal);
		}

		[Fact]
		public void An_unset_connection_field_contributes_no_key_and_reads_back_unset()
		{
			DeployLeg leg = DeployLegWith(port: null, user: null, client: null, root: "D:/ws");
			leg.User = null;
			JourneyRecord record = Build(Seed(leg));
			string json = JsonSerializer.Serialize(record, UnrealOnboardJson.Options);

			// A null field clears its key rather than storing a value, so an unset input is an absent key — never "" and
			// never an explicit null.
			Assert.DoesNotContain(DeployLeg.PortKey, json, StringComparison.Ordinal);
			Assert.DoesNotContain(DeployLeg.UserKey, json, StringComparison.Ordinal);
			Assert.DoesNotContain(DeployLeg.ClientKey, json, StringComparison.Ordinal);

			JourneyRecord restored = JsonSerializer.Deserialize<JourneyRecord>(json, UnrealOnboardJson.Options)!;
			IFlightPlanContext context = new FlightPlanContext(restored.FlightPlan);
			Assert.Equal(new[] { DeployLeg.RootKey, "deploy.tool.id" }, restored.FlightPlan.Keys.OrderBy(key => key, StringComparer.Ordinal));
			Assert.Null(context.Get<string>(DeployLeg.PortKey));
			Assert.Null(context.Get<string>(DeployLeg.UserKey));
			Assert.Null(context.Get<string>(DeployLeg.ClientKey));
			Assert.Equal("D:/ws", context.Get<string>(DeployLeg.RootKey));
		}

		[Fact]
		public void Missing_required_field_fails_loud()
		{
			// A truncated record missing the required displayName must throw, not deserialize a half-null record.
			string json = "{\"id\":\"journey-1\",\"packageIdentifier\":\"pkg-1\",\"createdAt\":\"2026-07-23T10:00:00+00:00\",\"status\":\"Completed\",\"flightPlan\":{}}";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<JourneyRecord>(json, UnrealOnboardJson.Options));
		}

		[Fact]
		public void A_record_missing_its_status_or_created_time_fails_loud()
		{
			// Both are structural, so a file missing either is corrupt — not a record that quietly reads as Queued (the
			// enum's default) or as the zero date. The history scan skips and logs it, as it does every other missing field.
			const string WithoutStatus = "{\"id\":\"journey-1\",\"displayName\":\"Deploy\",\"packageIdentifier\":\"pkg-1\",\"createdAt\":\"2026-07-23T10:00:00+00:00\",\"flightPlan\":{}}";
			const string WithoutCreatedAt = "{\"id\":\"journey-1\",\"displayName\":\"Deploy\",\"packageIdentifier\":\"pkg-1\",\"status\":\"Completed\",\"flightPlan\":{}}";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<JourneyRecord>(WithoutStatus, UnrealOnboardJson.Options));
			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<JourneyRecord>(WithoutCreatedAt, UnrealOnboardJson.Options));
		}
	}
}
