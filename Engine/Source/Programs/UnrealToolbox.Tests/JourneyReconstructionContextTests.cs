// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers what a past journey loaded from its folder (D-JHH-3) carries of its flight-plan context: the context read
	/// back off the loaded <see cref="Journey"/> holds the <b>flat</b> contents the record persisted — every key under the
	/// name the leg that wrote it used, no per-configurator section around them — unchanged from what the legs wrote, for
	/// a journey that completed and for one whose leg wrote a key and then threw. The rest of the load is asserted in the
	/// same tests, so the context read is proven without the flow it rides on going unchecked: the package is re-parsed
	/// from <c>travel-package.json</c> with the catalog's own parser, times/status come from <c>journey.json</c>, and the
	/// output is hydrated from <c>output.log</c>.
	/// <para>
	/// The multi-leg scenario uses fake legs, as <see cref="JourneyExecutionPersistenceTests"/> does: only one leg type
	/// exists (deploy) and a boarding pass declares exactly one entry, so a real journey where one leg writes a key
	/// another reads is unreachable.
	/// </para>
	/// </summary>
	public class JourneyReconstructionContextTests
	{
		const string SeedKey = "stage.workspace";
		const string WrittenKey = "stage.synced-cl";

		// Genuine v0.02 boarding-pass JSON, so the catalog's own parser re-parses the folder's travel-package.json on open
		// (description => the user-facing label, stream => the Stream facet).
		const string PackageRawJson = "{\"version\":\"v0.02\",\"description\":\"Cinematics Trailer\",\"stream\":\"//Fortnite/Main\"}";

		[Fact]
		public async Task A_loaded_journey_reads_back_the_flat_context_the_legs_wrote()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// Leg "a" seeds a key at confirm and writes a second one while it runs; leg "b" depends on it and adds nothing,
			// so what reconstruction reads back is exactly what leg "a" put in the context.
			ScriptedLeg writer = new ScriptedLeg(
				(context, output) =>
				{
					context.Set(WrittenKey, "cl-12345");
					output.Write(new OutputLine("hello from the writing leg", OutputSource.StdOut));
					return Task.FromResult(LegResult.Completed);
				},
				context => context.Set(SeedKey, "ws-client"));
			ScriptedLeg reader = new ScriptedLeg((context, output) => Task.FromResult(LegResult.Completed));

			await RunToRelease(coordinator, MakeJourney("j-recon", Declare(writer, "a"), Declare(reader, "b", "a")));

			Journey? past = coordinator.LoadPastJourney("j-recon");
			Assert.NotNull(past);

			// The context is flat: the keys are the legs' own key names, with no configurator-id section wrapping them, and
			// each value is what the leg wrote.
			Assert.Equal(new[] { WrittenKey, SeedKey }, past!.Context.Snapshot().Keys.OrderBy(key => key, StringComparer.Ordinal));
			Assert.Equal("ws-client", Value(past.Context, SeedKey));
			Assert.Equal("cl-12345", Value(past.Context, WrittenKey));

			// And it reads back as a context, not just as JSON: the loaded journey's own IFlightPlanContext returns the
			// same values through Get<T> that the legs set.
			Assert.Equal("ws-client", past.Context.Get<string>(SeedKey));
			Assert.Equal("cl-12345", past.Context.Get<string>(WrittenKey));

			// The rest of D-JHH-3's load, unchanged: the package re-parsed from travel-package.json with the catalog's own
			// parser (real RawJson, label, facet), times/status from journey.json, output from output.log.
			Assert.Equal("fortnite-cine", past.Pass.Identifier);
			Assert.Equal("Cinematics Trailer", past.Pass.Label);
			Assert.Equal(PackageRawJson, past.Pass.RawJson);
			Assert.Equal("//Fortnite/Main", Assert.Single(past.Pass.Facets).Value);
			Assert.Equal(JourneyState.Completed, past.State);
			Assert.NotNull(past.CreatedAt);
			Assert.NotNull(past.EndedAt);
			Assert.Equal("hello from the writing leg", Assert.Single(past.Output.Snapshot).Text);
		}

		[Fact]
		public async Task A_loaded_journey_reads_back_a_key_written_before_a_leg_threw()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// The mid-failure case: the leg writes a key and then throws, so the write never returned through a leg
			// completion. Opening the failed journey must still show it.
			ScriptedLeg thrower = new ScriptedLeg(
				(context, output) =>
				{
					context.Set(WrittenKey, "cl-12345");
					throw new InvalidOperationException("leg blew up after writing its key");
				},
				context => context.Set(SeedKey, "ws-client"));

			await RunToRelease(coordinator, MakeJourney("j-recon-midfail", Declare(thrower, "a")));

			Journey? past = coordinator.LoadPastJourney("j-recon-midfail");
			Assert.NotNull(past);

			Assert.Equal(JourneyState.Failed, past!.State);
			Assert.Equal("ws-client", Value(past.Context, SeedKey));
			Assert.Equal("cl-12345", Value(past.Context, WrittenKey));
			Assert.Equal("Cinematics Trailer", past.Pass.Label);
		}

		// --- Harness -----------------------------------------------------------------------------------------------

		static string? Value(IFlightPlanContext context, string key)
			=> context.Snapshot().TryGetValue(key, out JsonNode? node) ? node.GetValue<string>() : null;

		/// <summary>One declared entry paired with the leg it resolved to — its type is its id, as the real deploy entry's is.</summary>
		static ResolvedLeg Declare(ILeg leg, string id, params string[] dependsOn)
			=> new ResolvedLeg(new DeclaredLeg(id, id, dependsOn, null), leg);

		// Confirm's own sequence (FlightPlanViewModel.Confirm): one store per journey, each leg freezing its form input into
		// it before the journey exists — so the run starts from a seeded context, as in the product.
		static Journey MakeJourney(string journeyId, params ResolvedLeg[] legs)
		{
			FlightPlanContext context = new FlightPlanContext();
			foreach (ResolvedLeg leg in legs)
			{
				leg.Instance.SeedContext(context);
			}
			return new Journey(journeyId, "Deploy Fortnite Main", new BoardingPass("fortnite-cine", PackageRawJson, "//Fortnite/Main"), context, legs);
		}

		static UnrealOnboardCoordinator MakeCoordinator(IAppDirectories<UnrealOnboardPlugin> dirs)
			=> new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				new IPackageParser[] { new V002BoardingPassParser() },
				journey => new JourneyExecution(journey, dirs, new NoopLogger<JourneyExecution>()),
				dirs,
				new JourneyHistoryStore(dirs, new NoopLogger<JourneyHistoryStore>()),
				new JsonConfig<UnrealOnboardSettings>(FileReference.Combine(dirs.GetDataDirectory(), "UnrealOnboard.json")),
				new FakeToolService(),
				new FakeHost(),
				new NoopLogger<UnrealOnboardCoordinator>());

		// Enqueues through the coordinator and waits until the finished journey and its output log have been released.
		static async Task RunToRelease(UnrealOnboardCoordinator coordinator, Journey journey)
		{
			TaskCompletionSource released = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool wasActive = false;
			void OnHistoryChanged()
			{
				bool isActive = coordinator.Active.Any(candidate => string.Equals(candidate.Id, journey.Id, StringComparison.OrdinalIgnoreCase));
				wasActive |= isActive;
				if (wasActive && !isActive)
				{
					released.TrySetResult();
				}
			}
			coordinator.HistoryChanged += OnHistoryChanged;
			try
			{
				coordinator.Enqueue(journey);
				await released.Task.WaitAsync(TimeSpan.FromSeconds(30));
			}
			finally
			{
				coordinator.HistoryChanged -= OnHistoryChanged;
			}
		}

		/// <summary>
		/// A leg driven by two delegates — what it seeds at confirm, and what it does when it runs. Stands in for the second
		/// leg type that does not exist yet, which is the only way a journey where one leg writes for another is reachable.
		/// </summary>
		sealed class ScriptedLeg : ObservableObject, ILeg
		{
			readonly Func<IFlightPlanContext, IOutputWriter, Task<LegResult>> _run;
			readonly Action<IFlightPlanContext>? _seed;

			public ScriptedLeg(Func<IFlightPlanContext, IOutputWriter, Task<LegResult>> run, Action<IFlightPlanContext>? seed = null)
			{
				_run = run;
				_seed = seed;
			}

			public bool IsValid => true;

			public void SeedContext(IFlightPlanContext context) => _seed?.Invoke(context);

			public async Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
			{
				await Task.Yield();
				return await _run(context, output);
			}
		}

		sealed class FakeToolService : IHordeToolService
		{
			public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
				=> throw new NotSupportedException();
			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct)
				=> Task.FromResult<IReadOnlyList<CachedTool>>(Array.Empty<CachedTool>());
			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => Task.CompletedTask;
		}

		sealed class FakeHost : IToolboxPluginHost
		{
			public void UpdateStatus() { }
			public void OpenToolboxPage(ToolboxPage page) { }
			public void OpenToolsForUgs() { }
			public void OpenPluginSettings(Type pluginType) { }
			public IToolboxWindow ShowWindow(Avalonia.Controls.Control content, string title) => throw new NotSupportedException();
			public void RevealInFileBrowser(string path) { }
			public void ExitApplication() { }
		}

		// Points the plugin's data directory at a throwaway temp folder, cleaned up on dispose.
		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-recon-{Guid.NewGuid():N}"));
				DirectoryReference.CreateDirectory(_root);
			}

			public DirectoryReference GetDataDirectory() => _root;
			public DirectoryReference GetCacheDirectory() => _root;

			public void Dispose()
			{
				try
				{
					Directory.Delete(_root.FullName, recursive: true);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}
		}

		// Swallows all log entries — these tests assert observable state, not logging.
		sealed class NoopLogger<T> : ILogger<T>
		{
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => false;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter) { }
		}
	}
}
