// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Collections.Concurrent;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Logging;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the flight plan composed from resolved <see cref="ILeg"/> sections (D-LC-9): Confirm gated on every
	/// section's own validity, and confirm freezing each section into the one <see cref="IFlightPlanContext"/> the
	/// confirmed journey carries — including the single resolved <see cref="DeployLeg"/> today's journeys run, whose
	/// validity requires connection settings and a valid workspace name and root.
	/// </summary>
	public class FlightPlanCompositionTests
	{
		/// <summary>
		/// A section whose validity a test drives directly, recording the context confirm seeded it with. Shaped like
		/// <see cref="DeployLeg"/>'s form half: one required field, raising <see cref="IsValid"/> as it changes.
		/// </summary>
		[LegType("fake")]
		class FakeSection : ObservableObject, ILegEditor, ILeg
		{
			string? _value;
			string? _note;

			public FakeSection(string key, string? value = null)
			{
				Key = key;
				_value = value;
			}

			/// <summary>The context key this section seeds — distinct per section, so a test sees each one's own write.</summary>
			public string Key { get; }

			public string? Value
			{
				get => _value;
				set
				{
					SetProperty(ref _value, value);
					OnPropertyChanged(nameof(IsValid));
				}
			}

			/// <summary>A field this section's validity does not depend on, and never forwards to <see cref="IsValid"/>.</summary>
			public string? Note
			{
				get => _note;
				set => SetProperty(ref _note, value);
			}

			/// <summary>The context this section was seeded into, or null when confirm never reached it.</summary>
			public IFlightPlanContext? SeededInto { get; private set; }

			/// <summary>Raises the blanket "every property changed" notification a section reset performs.</summary>
			public void RaiseReset() => OnPropertyChanged((string?)null);

			public bool IsValid => !string.IsNullOrWhiteSpace(Value);

			public Exception? ValidationFailure { get; set; }
			public Func<CancellationToken, Task<bool>>? Validation { get; set; }
			public Task<bool> ValidateAsync(CancellationToken ct) => Validation?.Invoke(ct) ?? (ValidationFailure is Exception failure
				? Task.FromException<bool>(failure) : Task.FromResult(IsValid));

			public Action<IFlightPlanContext>? SeedAdditionalInputs { get; set; }

			public void SeedContext(IFlightPlanContext context)
			{
				SeededInto = context;
				context.Set(Key, Value);
				SeedAdditionalInputs?.Invoke(context);
			}

			public Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
				=> Task.FromResult(LegResult.Completed);
		}

		[LegType("fake-2")]
		sealed class SecondFakeSection : FakeSection
		{
			public SecondFakeSection(string key, string? value = null)
				: base(key, value)
			{
			}
		}

		/// <summary>A Perforce environment with no variables set. Shared Perforce defaults still apply.</summary>
		sealed class UnsetPerforceEnvironment : IPerforceEnvironment
		{
			public string? GetValue(string name) => null;
			public IReadOnlyDictionary<string, string> GetAllVariables() => ReadOnlyDictionary<string, string>.Empty;
		}

		sealed class NoWorkspaces : IP4WorkspaceProvider
		{
			public Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceValidation(null));

			public Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceList(Array.Empty<P4Workspace>(), port, user));
		}

		/// <summary>Execution-side dependencies the flight-plan form never touches — a call here is a test failure by itself.</summary>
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

		sealed class ValidationLogger : ILogger
		{
			public ConcurrentQueue<Exception> Failures { get; } = new();
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel level) => true;
			public void Log<TState>(LogLevel level, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (exception != null)
				{
					Failures.Enqueue(exception);
				}
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Closing_during_editor_validation_does_not_read_a_disposed_draft(bool confirming)
		{
			FakeSection section = new FakeSection("section", "set");
			OnboardFormTestCoordinator coordinator = Coordinator(section);
			ValidationLogger logger = new ValidationLogger();
			using FlightPlanViewModel plan = new FlightPlanViewModel(coordinator, "pkg-1", Pass(section), new[] { Resolved(section, 0) }, logger);
			await plan.CheckInputsAsync();
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<bool> release = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			section.Validation = _ =>
			{
				entered.TrySetResult();
				return release.Task;
			};
			Task pending = confirming ? plan.ConfirmAsync() : plan.CheckInputsAsync();
			try
			{
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				plan.Cancel();
			}
			finally
			{
				release.TrySetResult(true);
			}
			await pending.WaitAsync(TimeSpan.FromSeconds(5));

			Assert.Null(await plan.Result.WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.Empty(logger.Failures);
			Assert.Null(section.SeededInto);
			Assert.Empty(coordinator.Enqueued);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Unexpected_validation_failures_show_feedback_log_and_allow_retry(bool unrelatedCancellation)
		{
			Exception failure = unrelatedCancellation ? new OperationCanceledException("Fixture stopped.") : new InvalidOperationException("Fixture unavailable.");
			FakeSection section = new FakeSection("section", "set") { ValidationFailure = failure };
			ValidationLogger logger = new ValidationLogger();
			using FlightPlanViewModel plan = new FlightPlanViewModel(Coordinator(section), "pkg-1", Pass(section), new[] { Resolved(section, 0) }, logger);
			TaskCompletionSource finished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			void Changed(object? sender, System.ComponentModel.PropertyChangedEventArgs args)
			{
				if (!plan.IsCheckingInputs && plan.InputValidationMessage != null)
				{
					finished.TrySetResult();
				}
			}
			plan.PropertyChanged += Changed;
			try
			{
				Changed(null, new System.ComponentModel.PropertyChangedEventArgs(null));
				await finished.Task.WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				plan.PropertyChanged -= Changed;
			}
			Assert.False(plan.CanLaunch);
			Assert.True(plan.ShowValidationRetry);
			Assert.Contains("Check again", plan.InputValidationMessage);
			Assert.Same(failure, Assert.Single(logger.Failures));

			section.ValidationFailure = null;
			await plan.CheckInputsAsync();
			Assert.True(plan.CanLaunch);
			Assert.Null(plan.InputValidationMessage);
			section.ValidationFailure = failure;
			await plan.ConfirmAsync();
			Assert.False(plan.CanLaunch);
			Assert.True(plan.ShowValidationRetry);
			Assert.Contains("Check again", plan.InputValidationMessage);
			Assert.Null(section.SeededInto);
			Assert.Equal(2, logger.Failures.Count);
		}

		static BoardingPass MakePass() => new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main");

		sealed record CompositionPass(IReadOnlyList<DeclaredLeg> Declarations) : TravelPackage("pkg-1", "{}")
		{
			public override IReadOnlyList<Facet> Facets => Array.Empty<Facet>();
			public override IReadOnlyList<DeclaredLeg> Legs => Declarations;
		}

		static TravelPackage Pass(params ILegEditor[] sections)
			=> sections.Length == 1 && sections[0] is DeployLegViewModel ? MakePass()
				: new CompositionPass(sections.Select(Resolved).Select(section => section.Declaration).ToArray());

		static OnboardFormTestCoordinator Coordinator(params ILegEditor[] sections)
		{
			NoWorkspaces workspaces = new NoWorkspaces();
			UnusedHordeToolService tools = new UnusedHordeToolService();
			ILeg[] executors = sections.Select(section => section is DeployLegViewModel
				? new DeployLeg(workspaces, tools, new UnusedProcessRunner(), new UnattendedDeployResources()) : (ILeg)section).ToArray();
			return new OnboardFormTestCoordinator(new OnboardInputPreparation(() => LegRegistry.Build(executors), workspaces,
				new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Path.GetTempPath(), $"uc-flight-plan-{Guid.NewGuid():N}.json"))),
				new UnsetPerforceEnvironment(), tools, NullLogger<OnboardInputPreparation>.Instance, () => Array.Empty<OnboardDrive>()));
		}

		static FlightPlanViewModel Plan(TravelPackage? package, params ILegEditor[] sections)
			=> new FlightPlanViewModel(Coordinator(sections), "pkg-1", package, sections.Select(Resolved).ToArray());

		static FlightPlanLeg Resolved(ILegEditor section, int index)
		{
			string type = section is DeployLegViewModel ? "deploy" : section.GetType().GetCustomAttribute<LegTypeAttribute>()!.Type;
			return new FlightPlanLeg(new DeclaredLeg(type, $"leg-{index}", Array.Empty<string>(), null), section);
		}

		static DeployLegViewModel BuildDeployLeg()
		{
			NoWorkspaces workspaces = new NoWorkspaces();
			return new DeployLegViewModel(workspaces,
				new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Path.GetTempPath(), $"uc-flight-plan-{Guid.NewGuid():N}.json"))),
				new UnsetPerforceEnvironment(),
				NullLogger<DeployLegViewModel>.Instance) { Port = "ssl:fixture:1666" };
		}

		[Fact]
		public void A_section_short_of_what_it_needs_blocks_confirm()
		{
			FakeSection section = new FakeSection("a");
			using FlightPlanViewModel plan = Plan(Pass(section), section);

			Assert.False(plan.CanConfirm);
		}

		[Fact]
		public void Confirm_opens_only_once_every_section_is_valid()
		{
			FakeSection first = new FakeSection("a", "set");
			FakeSection second = new SecondFakeSection("b");
			using FlightPlanViewModel plan = Plan(Pass(first, second), first, second);

			// One invalid section is enough to hold the whole plan closed.
			Assert.False(plan.CanConfirm);

			second.Value = "set";

			Assert.True(plan.CanConfirm);
		}

		[Fact]
		public void A_package_declaring_no_legs_cannot_confirm()
		{
			using FlightPlanViewModel plan = Plan(Pass());

			Assert.False(plan.CanConfirm);
		}

		[Fact]
		public void A_sections_validity_change_re_raises_CanConfirm()
		{
			FakeSection section = new FakeSection("a");
			using FlightPlanViewModel plan = Plan(Pass(section), section);
			ConcurrentQueue<string?> changed = new ConcurrentQueue<string?>();
			plan.PropertyChanged += (sender, args) => changed.Enqueue(args.PropertyName);

			section.Value = "set";

			// The view re-reads CanConfirm off the notification; nothing polls the sections.
			Assert.Contains(nameof(FlightPlanViewModel.CanConfirm), changed);
		}

		[Fact]
		public void A_change_to_a_section_field_its_validity_ignores_still_re_raises_CanConfirm()
		{
			FakeSection section = new FakeSection("a", "set");
			using FlightPlanViewModel plan = Plan(Pass(section), section);
			ConcurrentQueue<string?> changed = new ConcurrentQueue<string?>();
			plan.PropertyChanged += (sender, args) => changed.Enqueue(args.PropertyName);

			// The gating tracks the notification itself, not IsValid's name — a section never has to remember to forward
			// to it for Confirm to keep up with the form.
			section.Note = "typed";

			Assert.Contains(nameof(FlightPlanViewModel.CanConfirm), changed);
			Assert.Contains(nameof(FlightPlanViewModel.CanLaunch), changed);
		}

		[Fact]
		public void A_sections_blanket_reset_re_raises_CanConfirm()
		{
			FakeSection section = new FakeSection("a", "set");
			using FlightPlanViewModel plan = Plan(Pass(section), section);
			ConcurrentQueue<string?> changed = new ConcurrentQueue<string?>();
			plan.PropertyChanged += (sender, args) => changed.Enqueue(args.PropertyName);

			// A null property name means "everything changed" — validity may have moved with it.
			section.RaiseReset();

			Assert.Contains(nameof(FlightPlanViewModel.CanConfirm), changed);
		}

		[Fact]
		public async Task Confirm_seeds_every_section_into_one_shared_context()
		{
			FakeSection first = new FakeSection("a", "first");
			FakeSection second = new SecondFakeSection("b", "second");
			using FlightPlanViewModel plan = Plan(Pass(first, second), first, second);
			Journey? confirmed = null;
			plan.Confirmed += journey => confirmed = journey;

			await plan.ConfirmAsync();

			// One store per journey, shared by every section — the carrier a later leg reads an earlier leg's keys from.
			Assert.NotNull(first.SeededInto);
			Assert.Same(first.SeededInto, second.SeededInto);
			Assert.Equal("first", first.SeededInto!.Get<string>("a"));
			Assert.Equal("second", first.SeededInto!.Get<string>("b"));
			Assert.NotNull(confirmed);
			Assert.Equal("first", confirmed!.Context.Get<string>("a"));
			first.SeededInto.Set("a", "changed after acceptance");
			Assert.Equal("first", confirmed.Context.Get<string>("a"));
		}

		[Fact]
		public async Task Confirmation_preserves_ephemeral_values_and_protects_explicit_null_leg_inputs()
		{
			FakeSection section = new FakeSection("ordinary", "accepted")
			{
				SeedAdditionalInputs = context =>
				{
					context.SetEphemeral("credential", "fixture-private-value");
					context.Set<string?>("explicit-null", null);
				}
			};
			using FlightPlanViewModel plan = Plan(Pass(section), section);
			Journey? accepted = null;
			plan.Confirmed += journey => accepted = journey;

			await plan.ConfirmAsync();

			Journey journey = Assert.IsType<Journey>(accepted);
			Assert.Equal("fixture-private-value", journey.ExecutionContext.Get<string>("credential"));
			Assert.Null(journey.Context.Get<string>("credential"));
			Assert.DoesNotContain("credential", journey.Context.Snapshot().Keys);
			Assert.Throws<InvalidOperationException>(() => journey.ExecutionContext.Set("explicit-null", "later output"));
		}

		[Fact]
		public async Task The_confirmed_journey_carries_the_package_and_its_resolved_sections()
		{
			FakeSection section = new FakeSection("a", "set");
			TravelPackage pass = Pass(section);
			using FlightPlanViewModel plan = Plan(pass, section);
			Journey? confirmed = null;
			plan.Confirmed += journey => confirmed = journey;

			await plan.ConfirmAsync();

			Assert.NotNull(confirmed);
			Assert.Same(pass, confirmed!.Pass);
			// The journey carries the pair, not a bare instance: the runner orders execution by the declaration's
			// DependsOn and hands the leg its own declared config.
			ResolvedLeg resolved = Assert.Single(confirmed.Legs);
			Assert.Same(section, resolved.Instance);
			Assert.Equal("fake", resolved.Declaration.Type);
			Assert.Equal("pkg-1", confirmed.DisplayName);
			Assert.NotEmpty(confirmed.Id);
		}

		[Fact]
		public async Task Confirming_an_invalid_flight_plan_does_nothing()
		{
			FakeSection section = new FakeSection("a");
			using FlightPlanViewModel plan = Plan(Pass(section), section);
			bool confirmed = false;
			plan.Confirmed += journey => confirmed = true;

			await plan.ConfirmAsync();

			Assert.False(confirmed);
			Assert.Null(section.SeededInto);
		}

		[Fact]
		public async Task Confirming_without_a_resolved_package_does_nothing()
		{
			FakeSection section = new FakeSection("a", "set");
			using FlightPlanViewModel plan = Plan(null, section);
			bool confirmed = false;
			plan.Confirmed += journey => confirmed = true;

			await plan.ConfirmAsync();

			Assert.False(confirmed);
			Assert.Null(section.SeededInto);
		}

		[Fact]
		public void A_disposed_flight_plan_stops_tracking_its_sections()
		{
			FakeSection section = new FakeSection("a");
			FlightPlanViewModel plan = Plan(Pass(section), section);
			ConcurrentQueue<string?> changed = new ConcurrentQueue<string?>();
			plan.PropertyChanged += (sender, args) => changed.Enqueue(args.PropertyName);

			plan.Dispose();
			section.Value = "set";

			// The window is gone; the section (still live, still editable) no longer drives it.
			Assert.Empty(changed);
		}

		[Fact]
		public void The_resolved_deploy_leg_gates_confirm_on_its_workspace_root()
		{
			DeployLegViewModel leg = BuildDeployLeg();
			using FlightPlanViewModel plan = Plan(MakePass(), leg);
			ConcurrentQueue<string?> changed = new ConcurrentQueue<string?>();
			plan.PropertyChanged += (sender, args) => changed.Enqueue(args.PropertyName);

			// Clearing the suggested root must still prevent confirmation.
			leg.Root = null;
			Assert.False(plan.CanConfirm);

			leg.Port = "ssl:perforce:1666";
			leg.User = "buildmachine";
			leg.Client = "ws-client";

			Assert.False(plan.CanConfirm);

			leg.Root = Path.Combine(Path.GetTempPath(), "ws");

			Assert.True(plan.CanConfirm);
			Assert.Contains(nameof(FlightPlanViewModel.CanConfirm), changed);
		}

		[Fact]
		public async Task Confirming_the_deploy_leg_freezes_the_connection_the_user_confirmed()
		{
			DeployLegViewModel leg = BuildDeployLeg();
			string root = Path.Combine(Path.GetTempPath(), "ws-a");
			using FlightPlanViewModel plan = Plan(MakePass(), leg);
			Journey? confirmed = null;
			plan.Confirmed += journey => confirmed = journey;

			leg.Port = "ssl:perforce:1666";
			leg.User = "buildmachine";
			leg.SelectedWorkspace = new P4Workspace("ws-a", root, "//Project/Main");
			await plan.ConfirmAsync();

			Assert.NotNull(confirmed);
			Assert.Equal("ssl:perforce:1666", confirmed!.Context.Get<string>(DeployLeg.PortKey));
			Assert.Equal("buildmachine", confirmed.Context.Get<string>(DeployLeg.UserKey));
			Assert.Equal("ws-a", confirmed.Context.Get<string>(DeployLeg.ClientKey));
			Assert.Equal(root, confirmed.Context.Get<string>(DeployLeg.RootKey));

			// The form stays live behind the window: a later edit cannot reach the frozen store the run reads.
			leg.Root = "D:/edited-after-confirm";

			Assert.Equal(root, confirmed.Context.Get<string>(DeployLeg.RootKey));
		}
	}
}
