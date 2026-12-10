// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.IO;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the executor half of <see cref="DeployLeg"/> (D-LC-9): the confirmed Perforce connection crossing from the
	/// form section into the flight plan's shared context, and the run that reads it back — resolving the deploy tool
	/// directly through <see cref="IHordeToolService"/>, staging the journey's ticket, and launching deploy.exe contained
	/// with the ticket and connection flags.
	/// <para>
	/// The argument list and call sequence asserted here are the deploy path's established behaviour, captured verbatim
	/// so this file is the parity oracle on its own: <c>--ticket=&lt;journeyDir&gt;\boarding-pass.json</c> first, then
	/// <c>--root</c>, <c>--port</c>, <c>--user</c>, <c>--client</c> in that order, each in <c>--key=value</c> form and
	/// each omitted entirely when its value is unset.
	/// </para>
	/// </summary>
	public class DeployLegExecutionTests : IDisposable
	{
		[Fact]
		public async Task Confirmed_parameters_reach_deploy_without_changing_the_ticket()
		{
			BoardingPass pass = Assert.IsType<BoardingPass>(new BoardingPassParser().TryParsePackage("id", BoardingPassParametersTests.Ticket));
			FlightPlanContext context = AcceptedInputs(pass);
			Dictionary<string, BoardingPassParameterValue?> values = new Dictionary<string, BoardingPassParameterValue?>(pass.Parameters.CreateValues())
			{
				["--name"] = new ParameterText("literal \"quoted\" & | ; $()"),
			};
			pass.Parameters.Confirm(context, values);
			values["--name"] = new ParameterText("unconfirmed change");
			RecordingProcessRunner runner = new RecordingProcessRunner(new List<string>());
			DeployLeg leg = Build(new RecordingHordeToolService(_toolDir, new List<string>()), runner);
			CollectingOutputWriter output = new CollectingOutputWriter();
			await leg.ExecuteAsync(null, _journeyDir, pass, context, output, CancellationToken.None);
			Assert.NotNull(runner.Launch);
			Assert.Contains("--name=literal \"quoted\" & | ; $()", runner.Launch.Arguments);
			Assert.DoesNotContain("--name=unconfirmed change", runner.Launch.Arguments);
			Assert.Equal(BoardingPassParametersTests.Ticket, FileReference.ReadAllText(Ticket()));
			SplitOutputBlock block = Assert.IsType<SplitOutputBlock>(runner.Launch.Output);
			block.StdOut(new OutputLine("deployment progress", OutputSource.StdOut));
			Assert.NotNull(block.StdErr);
			block.StdErr(new OutputLine("deployment diagnostic", OutputSource.StdErr));
			Assert.Equal(new[] { new OutputLine("deployment progress", OutputSource.StdOut), new OutputLine("deployment diagnostic", OutputSource.StdErr) }, output.Lines);
		}

		[Fact]
		public async Task Invalid_required_parameters_fail_before_tool_resolution_or_staging()
		{
			BoardingPass pass = Assert.IsType<BoardingPass>(new BoardingPassParser().TryParsePackage("id", """{"version":"v0.02","parameters":{"--name":{"type":"string","label":"Name","required":true}}}"""));
			List<string> steps = new List<string>();
			RecordingProcessRunner runner = new RecordingProcessRunner(steps);
			DeployLeg leg = Build(new RecordingHordeToolService(_toolDir, steps), runner);
			BoardingPassParameterException error = await Assert.ThrowsAsync<BoardingPassParameterException>(() => leg.ExecuteAsync(null, _journeyDir, pass, new FlightPlanContext(), new CollectingOutputWriter(), CancellationToken.None));
			Assert.Contains("--name", error.Message);
			Assert.Empty(steps);
			Assert.False(FileReference.Exists(Ticket()));
		}

		readonly DirectoryReference _journeyDir = new DirectoryReference(
			Path.Combine(Path.GetTempPath(), $"uc-deploy-leg-run-{Guid.NewGuid():N}"));

		readonly DirectoryReference _toolDir = new DirectoryReference(
			Path.Combine(Path.GetTempPath(), $"uc-deploy-tool-{Guid.NewGuid():N}"));

		public DeployLegExecutionTests()
		{
			DirectoryReference.CreateDirectory(_journeyDir);
			DirectoryReference.CreateDirectory(_toolDir);
		}

		public void Dispose()
		{
			DeleteDirectory(_journeyDir);
			DeleteDirectory(_toolDir);
			GC.SuppressFinalize(this);
		}

		static void DeleteDirectory(DirectoryReference directory)
		{
			try
			{
				DirectoryReference.Delete(directory, true);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				// A leftover temp folder is not a test result.
			}
		}

		sealed class EmptyPerforceEnvironment : IPerforceEnvironment
		{
			public string? GetValue(string name) => null;
			public IReadOnlyDictionary<string, string> GetAllVariables() => ReadOnlyDictionary<string, string>.Empty;
		}

		sealed class EmptyP4WorkspaceProvider : IP4WorkspaceProvider
		{
			public P4WorkspaceValidation Result { get; set; } = new P4WorkspaceValidation(null);
			public Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
				=> Task.FromResult(Result);

			public Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceList(Array.Empty<P4Workspace>(), port, user));
		}

		sealed class SilentLogger<T> : ILogger<T>
		{
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;

			public bool IsEnabled(LogLevel logLevel) => false;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
			}
		}

		/// <summary>Resolves to a fixed tool directory, recording the identity it was asked for and the step order.</summary>
		sealed class RecordingHordeToolService : IHordeToolService
		{
			readonly DirectoryReference _directory;
			readonly List<string> _steps;

			public RecordingHordeToolService(DirectoryReference directory, List<string> steps)
			{
				_directory = directory;
				_steps = steps;
			}

			public List<(string ToolId, string? PinnedDeploymentId)> Resolves { get; } = new List<(string, string?)>();

			public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
			{
				_steps.Add("resolve");
				Resolves.Add((toolId, pinnedDeploymentId));
				return Task.FromResult(new ResolvedTool(toolId, _directory, pinnedDeploymentId ?? "latest-deployment", "1.0.0"));
			}

			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct) => throw new NotSupportedException();

			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
		}

		/// <summary>Captures the launch instead of starting a process, and hands back a handle with a scripted outcome.</summary>
		sealed class RecordingProcessRunner : IProcessRunner
		{
			readonly List<string> _steps;
			readonly FileReference? _ticket;
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public RecordingProcessRunner(List<string> steps, FileReference? ticket = null)
			{
				_steps = steps;
				_ticket = ticket;
			}

			/// <summary>The exit code the launched process reports; ignored once <see cref="WaitsForCancellation"/> is set.</summary>
			public int ExitCode { get; set; }

			/// <summary>When set, the wait stays in flight until the caller cancels it.</summary>
			public bool WaitsForCancellation { get; set; }

			public Task Started => _started.Task;

			public ContainedLaunch? Launch { get; private set; }

			/// <summary>Whether the deploy ticket was already on disk when the launch was started.</summary>
			public bool? TicketStagedBeforeLaunch { get; private set; }

			public FakeProcessHandle? Handle { get; private set; }

			public void Start(ILaunchBlock launch) => throw new NotSupportedException();

			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch)
			{
				_steps.Add("launch");
				TicketStagedBeforeLaunch = _ticket == null ? null : FileReference.Exists(_ticket);
				Launch = launch as ContainedLaunch;
				Handle = new FakeProcessHandle(ExitCode, WaitsForCancellation);
				_started.TrySetResult();
				return Handle;
			}
		}

		sealed class FakeProcessHandle : IAwaitableProcessHandle
		{
			readonly int _exitCode;
			readonly bool _waitsForCancellation;

			public FakeProcessHandle(int exitCode, bool waitsForCancellation)
			{
				_exitCode = exitCode;
				_waitsForCancellation = waitsForCancellation;
			}

			public bool Disposed { get; private set; }

			public async Task<int> WaitForExitAsync(CancellationToken ct)
			{
				if (_waitsForCancellation)
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, ct);
				}
				return _exitCode;
			}

			public ValueTask DisposeAsync()
			{
				Disposed = true;
				return default;
			}
		}

		sealed class CollectingOutputWriter : IOutputWriter
		{
			public List<OutputLine> Lines { get; } = new List<OutputLine>();

			public void Write(OutputLine line) => Lines.Add(line);
		}

		static BoardingPass MakePass() => new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main");

		static JsonConfig<UnrealOnboardSettings> Settings(string toolId = "deploy-tool-windows", string? pinnedDeploymentId = null)
		{
			// The store's in-memory Current is enough: nothing here loads or writes the file.
			JsonConfig<UnrealOnboardSettings> store = new JsonConfig<UnrealOnboardSettings>(
				new FileReference(Path.Combine(Path.GetTempPath(), $"uc-deploy-leg-{Guid.NewGuid():N}.json")));
			store.Current.DeployToolId = toolId;
			store.Current.DeployToolPinnedDeploymentId = pinnedDeploymentId;
			return store;
		}

		DeployLeg Build(IHordeToolService toolService, IProcessRunner processRunner)
			=> new DeployLeg(new EmptyP4WorkspaceProvider(), toolService, processRunner,
				new UnattendedDeployResources(_ => 64L << 30, ct => Task.Delay(Timeout.Infinite, ct)));

		static DeployLegViewModel Editor()
			=> new DeployLegViewModel(new EmptyP4WorkspaceProvider(), Settings(), new EmptyPerforceEnvironment(),
				new SilentLogger<DeployLegViewModel>());

		string AcceptedRoot => Path.Combine(_journeyDir.FullName, "accepted-workspace");

		FlightPlanContext AcceptedInputs(BoardingPass? pass = null, string toolId = "deploy-tool-windows", string? pin = null)
		{
			FlightPlanContext context = new FlightPlanContext();
			context.Set(DeployLeg.PortKey, "ssl:perforce:1666");
			context.Set(DeployLeg.UserKey, "buildmachine");
			context.Set(DeployLeg.ClientKey, "ws-client");
			context.Set(DeployLeg.RootKey, AcceptedRoot);
			context.Set(DeployLeg.ToolIdKey, toolId);
			context.Set(DeployLeg.ToolPinKey, pin);
			context.Set(DeployLeg.WorkspaceReviewKey, new OnboardWorkspaceReview("ssl:perforce:1666", "buildmachine", "ws-client",
				AcceptedRoot, pass?.Stream ?? "//Project/Main", new P4WorkspaceValidation(null)));
			return context;
		}

		FileReference Ticket() => FileReference.Combine(_journeyDir, "boarding-pass.json");

		[Fact]
		public void The_confirmed_connection_crosses_into_the_context_under_this_legs_keys()
		{
			DeployLegViewModel leg = Editor();
			leg.Port = "ssl:perforce:1666";
			leg.User = "buildmachine";
			leg.Client = "ws-client";
			leg.Root = "D:/ws";
			FlightPlanContext context = new FlightPlanContext();

			leg.SeedContext(context);

			Assert.Equal("ssl:perforce:1666", context.Get<string>("deploy.p4.port"));
			Assert.Equal("buildmachine", context.Get<string>("deploy.p4.user"));
			Assert.Equal("ws-client", context.Get<string>("deploy.p4.client"));
			Assert.Equal("D:/ws", context.Get<string>("deploy.p4.root"));
		}

		[Fact]
		public void An_unset_field_seeds_nothing_rather_than_an_empty_value()
		{
			DeployLegViewModel leg = Editor();
			leg.User = null;
			leg.Root = "D:/ws";
			FlightPlanContext context = new FlightPlanContext();

			leg.SeedContext(context);

			// A null field clears its key: the run sees "unset", never an empty string standing in for a value.
			Assert.Null(context.Get<string>("deploy.p4.port"));
			Assert.Null(context.Get<string>("deploy.p4.user"));
			Assert.Null(context.Get<string>("deploy.p4.client"));
			Assert.Equal(new[] { "deploy.tool.id", "deploy.p4.root" }, new List<string>(context.Snapshot().Keys));
		}

		[Fact]
		public async Task A_run_resolves_the_tool_stages_the_ticket_then_launches_deploy_with_the_full_command_line()
		{
			List<string> steps = new List<string>();
			RecordingHordeToolService toolService = new RecordingHordeToolService(_toolDir, steps);
			RecordingProcessRunner runner = new RecordingProcessRunner(steps, Ticket());
			DeployLeg leg = Build(toolService, runner);
			BoardingPass pass = MakePass();

			FlightPlanContext context = AcceptedInputs(pass, pin: "6512c0f8e1b2a3d4c5b6a7f8");

			LegResult result = await leg.ExecuteAsync(null, _journeyDir, pass, context, new CollectingOutputWriter(), CancellationToken.None);

			Assert.Equal(LegResult.Completed, result);

			// Resolve the tool directory, stage the ticket, launch with it — in that order.
			Assert.Equal(new[] { "resolve", "launch" }, steps);
			Assert.Equal(("deploy-tool-windows", "6512c0f8e1b2a3d4c5b6a7f8"), Assert.Single(toolService.Resolves));
			Assert.True(runner.TicketStagedBeforeLaunch);
			Assert.Equal(pass.RawJson, FileReference.ReadAllText(Ticket()));

			// deploy.exe out of the resolved tool directory — the entry binary is this leg's knowledge (D-LC-4).
			Assert.NotNull(runner.Launch);
			ContainedLaunch launch = runner.Launch;
			Assert.Equal(FileReference.Combine(_toolDir, "deploy.exe").FullName, launch.Executable);
			Assert.Equal(
				new[]
				{
					$"--ticket={Ticket().FullName}",
					$"--root={AcceptedRoot}",
					"--port=ssl:perforce:1666",
					"--user=buildmachine",
					"--client=ws-client",
				},
				launch.Arguments);
		}

		[Fact]
		public void An_unset_connection_value_contributes_no_flag()
		{
			FlightPlanContext context = new FlightPlanContext();
			context.Set(DeployLeg.RootKey, AcceptedRoot);
			context.Set(DeployLeg.ClientKey, "   ");
			Assert.Equal(new[] { $"--ticket={Ticket().FullName}", $"--root={AcceptedRoot}" }, DeployLeg.BuildArguments(context, Ticket()));
		}

		[Fact]
		public async Task A_run_without_accepted_input_cannot_start_a_process()
		{
			RecordingProcessRunner runner = new RecordingProcessRunner(new List<string>());
			DeployLeg leg = Build(new RecordingHordeToolService(_toolDir, new List<string>()), runner);
			OnboardRequirementException failure = await Assert.ThrowsAsync<OnboardRequirementException>(() => leg.ExecuteAsync(
				null, _journeyDir, MakePass(), new FlightPlanContext(), new CollectingOutputWriter(), CancellationToken.None));
			Assert.Equal(OnboardRequirementKind.Input, failure.Requirement.Kind);
			Assert.Null(runner.Launch);
		}

		[Fact]
		public async Task An_unattended_run_uses_accepted_input_and_closes_stdin()
		{
			RecordingProcessRunner runner = new RecordingProcessRunner(new List<string>());
			DeployLeg executor = Build(new RecordingHordeToolService(_toolDir, new List<string>()), runner);
			FlightPlanContext context = AcceptedInputs();
			context.Set(DeployLeg.UnattendedKey, true);
			context.ProtectInputs();
			await executor.ExecuteAsync(null, _journeyDir, MakePass(), context, new CollectingOutputWriter(), CancellationToken.None);
			ContainedLaunch launch = Assert.IsType<ContainedLaunch>(runner.Launch);
			Assert.True(launch.CloseStandardInput);
			Assert.Contains($"--root={AcceptedRoot}", launch.Arguments);
			Assert.Contains("--user=buildmachine", launch.Arguments);
		}

		[Fact]
		public async Task Execution_uses_the_effective_tool_identity_frozen_during_preparation()
		{
			List<string> steps = new List<string>();
			RecordingHordeToolService toolService = new RecordingHordeToolService(_toolDir, steps);
			DeployLeg leg = Build(toolService, new RecordingProcessRunner(steps));
			await leg.ExecuteAsync(JsonNode.Parse("""{ "toolId": "different-unaccepted-tool" }"""), _journeyDir,
				MakePass(), AcceptedInputs(toolId: "accepted-tool", pin: "accepted-deployment"), new CollectingOutputWriter(), CancellationToken.None);
			Assert.Equal(("accepted-tool", "accepted-deployment"), Assert.Single(toolService.Resolves));
		}

		[Fact]
		public async Task Output_from_both_streams_reaches_the_journeys_writer_tagged()
		{
			RecordingProcessRunner runner = new RecordingProcessRunner(new List<string>());
			DeployLeg leg = Build(new RecordingHordeToolService(_toolDir, new List<string>()), runner);
			CollectingOutputWriter output = new CollectingOutputWriter();

			await leg.ExecuteAsync(null, _journeyDir, MakePass(), AcceptedInputs(), output, CancellationToken.None);

			// Both streams target the same writer — the line already carries its source tag, so the distinction survives.
			Assert.NotNull(runner.Launch);
			SplitOutputBlock block = Assert.IsType<SplitOutputBlock>(runner.Launch.Output);
			Assert.NotNull(block.StdErr);
			block.StdOut(new OutputLine("syncing", OutputSource.StdOut));
			block.StdErr(new OutputLine("warning", OutputSource.StdErr));

			Assert.Equal(
				new[] { new OutputLine("syncing", OutputSource.StdOut), new OutputLine("warning", OutputSource.StdErr) },
				output.Lines);
		}

		[Fact]
		public async Task A_zero_exit_code_completes_the_leg()
		{
			RecordingProcessRunner runner = new RecordingProcessRunner(new List<string>()) { ExitCode = 0 };
			DeployLeg leg = Build(new RecordingHordeToolService(_toolDir, new List<string>()), runner);

			LegResult result = await leg.ExecuteAsync(null, _journeyDir, MakePass(), AcceptedInputs(), new CollectingOutputWriter(), CancellationToken.None);

			Assert.Equal(LegResult.Completed, result);
			Assert.NotNull(runner.Handle);
			Assert.True(runner.Handle.Disposed);
		}

		[Fact]
		public async Task A_non_zero_exit_code_fails_the_leg()
		{
			// A failing deploy is a result, not an exception — the journey fails, nothing throws out of the leg.
			RecordingProcessRunner runner = new RecordingProcessRunner(new List<string>()) { ExitCode = 3 };
			DeployLeg leg = Build(new RecordingHordeToolService(_toolDir, new List<string>()), runner);

			LegResult result = await leg.ExecuteAsync(null, _journeyDir, MakePass(), AcceptedInputs(), new CollectingOutputWriter(), CancellationToken.None);

			Assert.Equal(LegResult.Failed, result);
			Assert.NotNull(runner.Handle);
			Assert.True(runner.Handle.Disposed);
		}

		[Fact]
		public async Task A_cancelled_wait_cancels_the_leg_and_tears_the_process_tree_down()
		{
			RecordingProcessRunner runner = new RecordingProcessRunner(new List<string>()) { WaitsForCancellation = true };
			DeployLeg leg = Build(new RecordingHordeToolService(_toolDir, new List<string>()), runner);
			using CancellationTokenSource cancellation = new CancellationTokenSource();

			Task<LegResult> execution = leg.ExecuteAsync(null, _journeyDir, MakePass(), AcceptedInputs(), new CollectingOutputWriter(), cancellation.Token);
			await runner.Started.WaitAsync(TimeSpan.FromSeconds(30));
			cancellation.Cancel();
			LegResult result = await execution.WaitAsync(TimeSpan.FromSeconds(30));

			Assert.Equal(LegResult.Cancelled, result);
			Assert.NotNull(runner.Handle);
			Assert.True(runner.Handle.Disposed);
		}

		[Fact]
		public async Task A_cancelled_ticket_write_does_not_launch_deploy()
		{
			List<string> steps = new List<string>();
			RecordingProcessRunner runner = new RecordingProcessRunner(steps);
			DeployLeg leg = Build(new RecordingHordeToolService(_toolDir, steps), runner);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => leg.ExecuteAsync(
				null, _journeyDir, MakePass(), AcceptedInputs(), new CollectingOutputWriter(), cancellation.Token));

			Assert.Equal(new[] { "resolve" }, steps);
			Assert.Null(runner.Launch);
			Assert.False(FileReference.Exists(Ticket()));
		}

		[Fact]
		public async Task A_tool_resolution_failure_fails_the_run_before_anything_is_staged_or_launched()
		{
			// The tool service's typed failure (D-EH-1) surfaces to the runner: the ticket is never written and deploy.exe
			// never starts.
			List<string> steps = new List<string>();
			RecordingProcessRunner runner = new RecordingProcessRunner(steps);
			DeployLeg leg = Build(new FailingHordeToolService(), runner);

			await Assert.ThrowsAsync<HordeToolException>(() => leg.ExecuteAsync(
				null, _journeyDir, MakePass(), AcceptedInputs(), new CollectingOutputWriter(), CancellationToken.None));

			Assert.Empty(steps);
			Assert.Null(runner.Launch);
			Assert.False(FileReference.Exists(Ticket()));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Workspace_changes_during_tool_provisioning_prevent_process_launch(bool changedIntoFile)
		{
			EmptyP4WorkspaceProvider provider = new EmptyP4WorkspaceProvider();
			DelayedToolService tools = new DelayedToolService(_toolDir);
			RecordingProcessRunner runner = new RecordingProcessRunner(new List<string>());
			DeployLeg executor = new DeployLeg(provider, tools, runner,
				new UnattendedDeployResources(_ => 64L << 30, ct => Task.Delay(Timeout.Infinite, ct)));
			FlightPlanContext context = AcceptedInputs();
			string root = AcceptedRoot;
			Task<LegResult> execution = executor.ExecuteAsync(null, _journeyDir, MakePass(), context, new CollectingOutputWriter(), CancellationToken.None);
			Exception? testFailure = null;
			try
			{
				await tools.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				if (changedIntoFile)
				{
					await File.WriteAllTextAsync(root, "created during provisioning");
				}
				else
				{
					provider.Result = new P4WorkspaceValidation(null, new P4Workspace("ws-client", root, "//Fixture/Changed"));
				}
			}
			catch (Exception exception)
			{
				testFailure = exception;
				throw;
			}
			finally
			{
				tools.Release.TrySetResult();
				try
				{
					await execution.WaitAsync(TimeSpan.FromSeconds(5));
				}
				catch (OnboardRequirementException)
				{
				}
				catch (Exception cleanupFailure) when (testFailure != null)
				{
					throw new AggregateException("The test and its deployment cleanup both failed.", testFailure, cleanupFailure);
				}
			}
			OnboardRequirementException failure = await Assert.ThrowsAsync<OnboardRequirementException>(() => execution);
			Assert.Equal(changedIntoFile ? OnboardRequirementKind.Input : OnboardRequirementKind.Review, failure.Requirement.Kind);
			Assert.Null(runner.Launch);
		}

		sealed class DelayedToolService(DirectoryReference directory) : IHordeToolService
		{
			public TaskCompletionSource Started { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource Release { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public async Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
			{
				Started.TrySetResult();
				await Release.Task.WaitAsync(ct);
				return new ResolvedTool(toolId, directory, pinnedDeploymentId ?? "latest", "fixture");
			}
			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct) => throw new NotSupportedException();
			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
		}

		sealed class FailingHordeToolService : IHordeToolService
		{
			public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
				=> throw new HordeToolException($"Tool '{toolId}' is unavailable.");

			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct) => throw new NotSupportedException();

			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
		}
	}
}
