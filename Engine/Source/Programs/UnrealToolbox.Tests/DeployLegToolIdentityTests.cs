// Copyright Epic Games, Inc. All Rights Reserved.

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
	/// Covers the tool identity <see cref="DeployLeg"/> runs with (D-STM-2 as amended by D-LC-9): the declaring package
	/// entry's own leg config first — <c>{ "toolId": …, "pinnedDeploymentId": … }</c> — with each key independently
	/// falling back to the persisted setting the form section seeds. Today's single declared deploy leg carries no
	/// config, so the fallback path is the live one and must resolve exactly what the setting holds.
	/// </summary>
	public class DeployLegToolIdentityTests
	{
		sealed class EmptyPerforceEnvironment : IPerforceEnvironment
		{
			public string? GetValue(string name) => null;
			public IReadOnlyDictionary<string, string> GetAllVariables() => ReadOnlyDictionary<string, string>.Empty;
		}

		sealed class EmptyP4WorkspaceProvider : IP4WorkspaceProvider
		{
			public Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceValidation(null));

			public Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceList(Array.Empty<P4Workspace>(), port, user));
		}

		/// <summary>Execution dependencies tool-identity resolution never touches — a call here is a test failure by itself.</summary>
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

		// Captures warning-level log entries so the malformed-config path can be asserted as logged, not silent.
		sealed class CapturingLogger<T> : ILogger<T>
		{
			public List<string> Warnings { get; } = new List<string>();

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;

			public bool IsEnabled(LogLevel logLevel) => true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel == LogLevel.Warning)
				{
					Warnings.Add(formatter(state, exception));
				}
			}
		}

		// A leg whose persisted setting names this tool id and pin; the store's in-memory Current is enough — nothing
		// here loads or writes the file.
		static DeployLeg Build(string toolId = "deploy-tool-windows", string? pinnedDeploymentId = null, ILogger<DeployLeg>? logger = null)
		{
			JsonConfig<UnrealOnboardSettings> store = new JsonConfig<UnrealOnboardSettings>(
				new FileReference(Path.Combine(Path.GetTempPath(), $"uc-deploy-leg-{Guid.NewGuid():N}.json")));
			store.Current.DeployToolId = toolId;
			store.Current.DeployToolPinnedDeploymentId = pinnedDeploymentId;

			return new DeployLeg(
				new EmptyP4WorkspaceProvider(),
				store,
				new EmptyPerforceEnvironment(),
				new UnusedHordeToolService(),
				new UnusedProcessRunner(),
				logger ?? new CapturingLogger<DeployLeg>());
		}

		[Fact]
		public void A_declared_config_overrides_the_persisted_setting()
		{
			DeployLeg leg = Build("deploy-tool-windows", "6512c0f8e1b2a3d4c5b6a7f8");

			(string toolId, string? pinnedDeploymentId) = leg.ResolveToolIdentity(
				JsonNode.Parse("""{ "toolId": "deploy-tool-linux", "pinnedDeploymentId": "aa11bb22cc33dd44ee55ff66" }"""));

			Assert.Equal("deploy-tool-linux", toolId);
			Assert.Equal("aa11bb22cc33dd44ee55ff66", pinnedDeploymentId);
		}

		[Fact]
		public void No_declared_config_resolves_the_persisted_setting_unchanged()
		{
			// The path every package takes today: the single declared deploy leg carries no config (BoardingPass.Legs).
			DeployLeg leg = Build("deploy-tool-windows", "6512c0f8e1b2a3d4c5b6a7f8");

			(string toolId, string? pinnedDeploymentId) = leg.ResolveToolIdentity(null);

			Assert.Equal("deploy-tool-windows", toolId);
			Assert.Equal("6512c0f8e1b2a3d4c5b6a7f8", pinnedDeploymentId);
			Assert.Equal(leg.ToolId, toolId);
			Assert.Equal(leg.PinnedDeploymentId, pinnedDeploymentId);
		}

		[Fact]
		public void An_unpinned_setting_with_no_declared_config_resolves_latest()
		{
			// Null pinned deployment means latest — the default, and never an empty string standing in for unset.
			DeployLeg leg = Build();

			(string toolId, string? pinnedDeploymentId) = leg.ResolveToolIdentity(null);

			Assert.Equal("deploy-tool-windows", toolId);
			Assert.Null(pinnedDeploymentId);
		}

		[Fact]
		public void A_config_carrying_neither_key_resolves_the_persisted_setting()
		{
			DeployLeg leg = Build("deploy-tool-windows", "6512c0f8e1b2a3d4c5b6a7f8");

			(string toolId, string? pinnedDeploymentId) = leg.ResolveToolIdentity(JsonNode.Parse("""{ "somethingElse": true }"""));

			Assert.Equal("deploy-tool-windows", toolId);
			Assert.Equal("6512c0f8e1b2a3d4c5b6a7f8", pinnedDeploymentId);
		}

		[Fact]
		public void A_declared_tool_id_alone_keeps_the_settings_pin()
		{
			// Only the key the config names is overridden — a package naming a tool does not blank the user's pin.
			DeployLeg leg = Build("deploy-tool-windows", "6512c0f8e1b2a3d4c5b6a7f8");

			(string toolId, string? pinnedDeploymentId) = leg.ResolveToolIdentity(JsonNode.Parse("""{ "toolId": "deploy-tool-linux" }"""));

			Assert.Equal("deploy-tool-linux", toolId);
			Assert.Equal("6512c0f8e1b2a3d4c5b6a7f8", pinnedDeploymentId);
		}

		[Fact]
		public void A_declared_pin_alone_keeps_the_settings_tool_id()
		{
			DeployLeg leg = Build("deploy-tool-windows");

			(string toolId, string? pinnedDeploymentId) = leg.ResolveToolIdentity(JsonNode.Parse("""{ "pinnedDeploymentId": "aa11bb22cc33dd44ee55ff66" }"""));

			Assert.Equal("deploy-tool-windows", toolId);
			Assert.Equal("aa11bb22cc33dd44ee55ff66", pinnedDeploymentId);
		}

		[Fact]
		public void A_null_or_blank_declared_value_is_unset_and_takes_the_setting()
		{
			DeployLeg leg = Build("deploy-tool-windows", "6512c0f8e1b2a3d4c5b6a7f8");

			(string toolId, string? pinnedDeploymentId) = leg.ResolveToolIdentity(
				JsonNode.Parse("""{ "toolId": "   ", "pinnedDeploymentId": null }"""));

			Assert.Equal("deploy-tool-windows", toolId);
			Assert.Equal("6512c0f8e1b2a3d4c5b6a7f8", pinnedDeploymentId);
		}

		[Fact]
		public void The_declared_keys_are_read_the_way_the_plugin_reads_all_its_json()
		{
			// UnrealOnboardJson's convention is camelCase written, case-insensitive read — the same shape a hand-authored
			// package gets everywhere else in the plugin.
			DeployLeg leg = Build();

			(string toolId, string? pinnedDeploymentId) = leg.ResolveToolIdentity(
				JsonNode.Parse("""{ "ToolId": "deploy-tool-linux", "PinnedDeploymentId": "aa11bb22cc33dd44ee55ff66" }"""));

			Assert.Equal("deploy-tool-linux", toolId);
			Assert.Equal("aa11bb22cc33dd44ee55ff66", pinnedDeploymentId);
		}

		[Fact]
		public void A_config_that_is_not_an_object_declares_nothing_and_is_logged()
		{
			// Hand-authored package data: a wrong-shaped config degrades to the configured tool instead of failing the run,
			// the same way the plugin's other readers of authored JSON degrade.
			CapturingLogger<DeployLeg> logger = new CapturingLogger<DeployLeg>();
			DeployLeg leg = Build("deploy-tool-windows", "6512c0f8e1b2a3d4c5b6a7f8", logger);

			(string toolId, string? pinnedDeploymentId) = leg.ResolveToolIdentity(JsonNode.Parse("[1, 2, 3]"));

			Assert.Equal("deploy-tool-windows", toolId);
			Assert.Equal("6512c0f8e1b2a3d4c5b6a7f8", pinnedDeploymentId);
			Assert.Contains("using the configured deploy tool", Assert.Single(logger.Warnings));
		}

		[Fact]
		public void A_wrong_typed_declared_value_declares_nothing_and_is_logged()
		{
			CapturingLogger<DeployLeg> logger = new CapturingLogger<DeployLeg>();
			DeployLeg leg = Build("deploy-tool-windows", "6512c0f8e1b2a3d4c5b6a7f8", logger);

			(string toolId, string? pinnedDeploymentId) = leg.ResolveToolIdentity(JsonNode.Parse("""{ "toolId": 123 }"""));

			Assert.Equal("deploy-tool-windows", toolId);
			Assert.Equal("6512c0f8e1b2a3d4c5b6a7f8", pinnedDeploymentId);
			Assert.Contains("using the configured deploy tool", Assert.Single(logger.Warnings));
		}

		[Fact]
		public void A_well_formed_config_logs_nothing()
		{
			CapturingLogger<DeployLeg> logger = new CapturingLogger<DeployLeg>();
			DeployLeg leg = Build(logger: logger);

			leg.ResolveToolIdentity(JsonNode.Parse("""{ "toolId": "deploy-tool-linux" }"""));
			leg.ResolveToolIdentity(null);

			Assert.Empty(logger.Warnings);
		}

		[Fact]
		public void A_later_edit_to_the_form_is_what_a_configless_leg_resolves()
		{
			// The form half and the executor half are one instance: the tool identity the user leaves in the form is what
			// a package declaring no config runs with.
			DeployLeg leg = Build();

			leg.ToolId = "deploy-tool-linux";
			leg.PinnedDeploymentId = "aa11bb22cc33dd44ee55ff66";

			(string toolId, string? pinnedDeploymentId) = leg.ResolveToolIdentity(null);

			Assert.Equal("deploy-tool-linux", toolId);
			Assert.Equal("aa11bb22cc33dd44ee55ff66", pinnedDeploymentId);
		}
	}
}
