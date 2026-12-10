// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers what happens when a cached tool version is reclaimed while a journey is using it (D-LC-9): the reclaim is
	/// not refused — the plugin tracks no in-use set — and the leg that resolved that version fails on the executable
	/// that is no longer there, surfacing the process layer's typed <see cref="ProcessNotFoundException"/> and failing the
	/// journey with that message in its log. Neither an unhandled crash nor a silent success.
	/// <para>
	/// The path is the real one throughout: the real <see cref="JourneyExecution"/>, the real <see cref="DeployLeg"/>, the
	/// real <see cref="ProcessRunner"/> (so the launch is genuinely attempted), and the real
	/// <see cref="HordeToolService"/>'s reclaim. Only provisioning is faked, since extraction needs Horde — the fake
	/// writes the same <c>&lt;cache&gt;/&lt;toolId&gt;/&lt;deploymentId&gt;/</c> entry the reclaim addresses.
	/// </para>
	/// </summary>
	public class JourneyExecutionToolReclaimTests : IDisposable
	{
		const string ToolId = "deploy-tool-windows";
		const string DeploymentId = "6512c0f8e1b2a3d4c5b6a7f8";

		readonly TempAppDirectories _dirs = new TempAppDirectories();

		public void Dispose()
		{
			_dirs.Dispose();
			GC.SuppressFinalize(this);
		}

		[Fact]
		public async Task A_tool_reclaimed_between_resolving_it_and_launching_it_surfaces_the_typed_not_found_failure()
		{
			CacheProvisioningToolService toolService = new CacheProvisioningToolService(_dirs, Reclaim);
			DeployLeg leg = BuildLeg(toolService, new ProcessRunner());

			DirectoryReference journeyDir = DirectoryReference.Combine(_dirs.GetDataDirectory(), "journey-direct");
			DirectoryReference.CreateDirectory(journeyDir);

			ProcessNotFoundException failure = await Assert.ThrowsAsync<ProcessNotFoundException>(() => leg.ExecuteAsync(
				null, journeyDir, MakePass(), AcceptedInputs(), new CollectingOutputWriter(), CancellationToken.None));

			// The tool was provisioned and usable when the leg resolved it, so the reclaim is what the failure names.
			Assert.True(toolService.ExecutableProvisioned);
			Assert.Equal(FileReference.Combine(ToolDirectory, "deploy.exe").FullName, failure.Executable);

			// The reclaim went through while a journey was mid-run: no in-use protection exists to refuse it (D-LC-9).
			Assert.True(toolService.Reclaimed);
			Assert.False(DirectoryReference.Exists(ToolDirectory));
		}

		[Fact]
		public async Task A_cached_tool_reclaimed_mid_run_fails_the_journey_with_the_missing_executable_in_its_log()
		{
			CacheProvisioningToolService toolService = new CacheProvisioningToolService(_dirs, Reclaim);
			DeployLeg leg = BuildLeg(toolService, new ProcessRunner());

			Journey journey = new Journey(
				"j-reclaimed",
				"Deploy Project Main",
				MakePass(),
				AcceptedInputs(),
				new[] { new ResolvedLeg(new DeclaredLeg("deploy", "deploy", Array.Empty<string>(), null), leg) });

			await new JourneyExecution(journey, _dirs, NullLogger<JourneyExecution>.Instance).RunAsync(CancellationToken.None);

			// A natural, terminal failure — the run's existing catch turns the leg's throw into a failed journey with the
			// cause in the output, so the missing tool reads as what it is instead of as a crash or a silent success.
			Assert.Equal(JourneyState.Failed, journey.State);

			DirectoryReference journeyDir = JourneyPaths.JourneyDir(_dirs, journey.Id);
			string log = string.Join(Environment.NewLine, JourneyOutputReader.Read(journeyDir).Select(line => line.Text));
			Assert.Contains("Executable not found", log);
			Assert.Contains(FileReference.Combine(ToolDirectory, "deploy.exe").FullName, log);

			// The leg got as far as staging its ticket — the run failed at the launch, not before the tool was in use.
			Assert.True(FileReference.Exists(JourneyPaths.Ticket(journeyDir)));
		}

		/// <summary>The cache entry both the fake provisioning and the real reclaim address.</summary>
		DirectoryReference ToolDirectory => DirectoryReference.Combine(_dirs.GetCacheDirectory(), ToolId, DeploymentId);

		// The product's own reclaim (Tools tab -> per-version delete), through the real Horde tool service. Horde is
		// never reached: a reclaim is a disk operation.
		async Task Reclaim()
		{
			await using HordeToolService service = new HordeToolService(new UnusedHordeClientProvider(), _dirs, NullLogger<HordeToolService>.Instance);
			await service.DeleteAsync(ToolId, DeploymentId, CancellationToken.None);
		}

		DeployLeg BuildLeg(IHordeToolService toolService, IProcessRunner processRunner)
			=> new DeployLeg(new EmptyP4WorkspaceProvider(), toolService, processRunner,
				new UnattendedDeployResources());

		FlightPlanContext AcceptedInputs()
		{
			FlightPlanContext context = new FlightPlanContext();
			string root = Path.Combine(_dirs.GetDataDirectory().FullName, "workspace");
			context.Set(DeployLeg.PortKey, "fixture:1666");
			context.Set(DeployLeg.UserKey, "fixture-user");
			context.Set(DeployLeg.ClientKey, "fixture-client");
			context.Set(DeployLeg.RootKey, root);
			context.Set(DeployLeg.ToolIdKey, ToolId);
			context.Set(DeployLeg.ToolPinKey, DeploymentId);
			context.Set(DeployLeg.UnattendedKey, false);
			context.Set(DeployLeg.WorkspaceReviewKey, new OnboardWorkspaceReview("fixture:1666", "fixture-user", "fixture-client", root,
				"//Project/Main", new P4WorkspaceValidation(null)));
			return context;
		}

		static TravelPackage MakePass() => new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main");

		/// <summary>
		/// Provisions the cache entry a real extract would leave behind — the version directory with the tool's entry
		/// binary in it — so the leg resolves a tool that is genuinely there and usable.
		/// </summary>
		sealed class CacheProvisioningToolService : IHordeToolService
		{
			readonly IAppDirectories<UnrealOnboardPlugin> _dirs;
			readonly Func<Task> _reclaim;

			public CacheProvisioningToolService(IAppDirectories<UnrealOnboardPlugin> dirs, Func<Task> reclaim)
			{
				_dirs = dirs;
				_reclaim = reclaim;
			}

			/// <summary>Whether the entry binary was on disk before the reclaim removed its cache entry.</summary>
			public bool ExecutableProvisioned { get; private set; }
			public bool Reclaimed { get; private set; }

			public async Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
			{
				string deploymentId = pinnedDeploymentId ?? "latest-deployment";
				DirectoryReference toolDir = DirectoryReference.Combine(_dirs.GetCacheDirectory(), toolId, deploymentId);
				DirectoryReference.CreateDirectory(toolDir);
				FileReference executable = FileReference.Combine(toolDir, "deploy.exe");
				FileReference.WriteAllText(executable, string.Empty);
				ExecutableProvisioned = FileReference.Exists(executable);
				ResolvedTool resolved = new ResolvedTool(toolId, toolDir, deploymentId, "1.0.0");
				await _reclaim();
				Reclaimed = true;
				return resolved;
			}

			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct) => throw new NotSupportedException();

			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
		}

		sealed class CollectingOutputWriter : IOutputWriter
		{
			public List<OutputLine> Lines { get; } = new List<OutputLine>();

			public void Write(OutputLine line) => Lines.Add(line);
		}

		sealed class EmptyP4WorkspaceProvider : IP4WorkspaceProvider
		{
			public Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceValidation(null));

			public Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceList(Array.Empty<P4Workspace>(), port, user));
		}

		/// <summary>A reclaim is a disk operation — a call into Horde here is a test failure by itself.</summary>
		sealed class UnusedHordeClientProvider : IHordeClientProvider
		{
#pragma warning disable CS0067 // The stub never changes state.
			public event Action? OnStateChanged;
			public event Action? OnAccessTokenStateChanged;
#pragma warning restore CS0067

			public void Reset() => throw new NotSupportedException();

			public IHordeClientRef? GetClientRef() => throw new NotSupportedException();
		}

		// Points the plugin's data and cache directories at throwaway temp folders, cleaned up on dispose. Separate
		// folders, as the host's own implementation gives: the journey folders and the tool cache never share a root.
		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-reclaim-{Guid.NewGuid():N}"));
				DirectoryReference.CreateDirectory(GetDataDirectory());
				DirectoryReference.CreateDirectory(GetCacheDirectory());
			}

			public DirectoryReference GetDataDirectory() => DirectoryReference.Combine(_root, "data");

			public DirectoryReference GetCacheDirectory() => DirectoryReference.Combine(_root, "cache");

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
	}
}
