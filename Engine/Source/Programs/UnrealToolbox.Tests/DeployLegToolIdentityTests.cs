// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.IO;
using System.Linq;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>Shared preparation resolves and freezes each declared tool identity field with its independent settings fallback.</summary>
	public class DeployLegToolIdentityTests
	{
		[Theory]
		[InlineData(null, "settings-pin", "deploy-tool-windows", "settings-pin", false, false)]
		[InlineData(null, null, "deploy-tool-windows", null, false, false)]
		[InlineData("{\"somethingElse\":true}", "settings-pin", "deploy-tool-windows", "settings-pin", false, false)]
		[InlineData("{\"toolId\":\"deploy-tool-linux\"}", "settings-pin", "deploy-tool-linux", "settings-pin", true, false)]
		[InlineData("{\"pinnedDeploymentId\":\"declared-pin\"}", null, "deploy-tool-windows", "declared-pin", false, true)]
		[InlineData("{\"toolId\":\"deploy-tool-linux\",\"pinnedDeploymentId\":\"declared-pin\"}", "settings-pin", "deploy-tool-linux", "declared-pin", true, true)]
		[InlineData("{\"toolId\":\"   \",\"pinnedDeploymentId\":null}", "settings-pin", "deploy-tool-windows", "settings-pin", false, false)]
		[InlineData("{\"toolId\":\"   \",\"pinnedDeploymentId\":\"declared-pin\"}", "settings-pin", "deploy-tool-windows", "declared-pin", false, true)]
		[InlineData("{\"toolId\":\"deploy-tool-linux\",\"pinnedDeploymentId\":\"\"}", "settings-pin", "deploy-tool-linux", "settings-pin", true, false)]
		[InlineData("{\"ToolId\":\"deploy-tool-linux\",\"PinnedDeploymentId\":\"declared-pin\"}", "settings-pin", "deploy-tool-linux", "declared-pin", true, true)]
		public async Task Discovery_and_preparation_resolve_each_declared_identity_field_independently(string? config, string? settingsPin,
			string expectedTool, string? expectedPin, bool toolDeclared, bool pinDeclared)
		{
			Fixture fixture = new Fixture(settingsPin);
			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(fixture.Draft(config), CancellationToken.None);
			OnboardInputSource toolSource = toolDeclared ? OnboardInputSource.Package : OnboardInputSource.Settings;
			OnboardInputSource pinSource = pinDeclared ? OnboardInputSource.Package : OnboardInputSource.Settings;
			AssertIdentity(description, expectedTool, expectedPin, toolSource, pinSource);
			Assert.Empty(fixture.Tools.Checks);

			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, description.Draft, CancellationToken.None);

			AssertIdentity(result.Description, expectedTool, expectedPin, toolSource, pinSource);
			AssertPrepared(fixture, result, expectedTool, expectedPin);
			Assert.Empty(fixture.Logger.Warnings);
		}

		[Theory]
		[InlineData("[1,2,3]")]
		[InlineData("{\"toolId\":123}")]
		public async Task Malformed_declared_identity_falls_back_to_settings_and_logs_a_warning(string config)
		{
			Fixture fixture = new Fixture("settings-pin");
			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(fixture.Draft(config), CancellationToken.None);
			AssertIdentity(description, "deploy-tool-windows", "settings-pin", OnboardInputSource.Settings, OnboardInputSource.Settings);

			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, description.Draft, CancellationToken.None);

			AssertPrepared(fixture, result, "deploy-tool-windows", "settings-pin");
			Assert.Contains(fixture.Logger.Warnings, warning => warning.Contains("Using the configured deploy tool", StringComparison.Ordinal));
		}

		[Fact]
		public async Task Explicit_tool_edits_after_discovery_are_the_identity_frozen_for_preparation()
		{
			Fixture fixture = new Fixture();
			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(fixture.Draft(null), CancellationToken.None);
			OnboardInputDraft edited = description.Draft with
			{
				Values = new Dictionary<string, string?>(description.Draft.Values)
				{
					[OnboardInputNames.ToolId] = "edited-tool",
					[OnboardInputNames.ToolPin] = "edited-pin",
				},
			};

			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, edited, CancellationToken.None);

			AssertIdentity(result.Description, "edited-tool", "edited-pin", OnboardInputSource.ExplicitInput, OnboardInputSource.ExplicitInput);
			AssertPrepared(fixture, result, "edited-tool", "edited-pin");
			Assert.Equal("deploy-tool-windows", description.Draft.Values[OnboardInputNames.ToolId]);
			Assert.Null(description.Draft.Values[OnboardInputNames.ToolPin]);
		}

		static void AssertIdentity(OnboardInputDescription description, string toolId, string? pin,
			OnboardInputSource toolSource, OnboardInputSource pinSource)
		{
			OnboardInputField tool = description.Fields.Single(field => field.Name == OnboardInputNames.ToolId);
			OnboardInputField deployment = description.Fields.Single(field => field.Name == OnboardInputNames.ToolPin);
			Assert.Equal(new ParameterText(toolId), tool.EffectiveValue);
			Assert.Equal(pin == null ? null : new ParameterText(pin), deployment.EffectiveValue);
			Assert.Equal(toolSource, tool.Source);
			Assert.Equal(pinSource, deployment.Source);
		}

		static void AssertPrepared(Fixture fixture, OnboardPreparationResult result, string toolId, string? pin)
		{
			Assert.Equal(OnboardPreparationStatus.Ready, result.Status);
			PreparedOnboardOperation prepared = Assert.IsType<PreparedOnboardOperation>(result.Prepared);
			Assert.Equal(toolId, prepared.Inputs.Get<string>(DeployLeg.ToolIdKey));
			Assert.Equal(pin, prepared.Inputs.Get<string>(DeployLeg.ToolPinKey));
			Assert.Equal((toolId, pin), Assert.Single(fixture.Tools.Checks));
			Assert.Equal(0, fixture.Tools.Provisions);
			Assert.False(Directory.Exists(fixture.Root));
		}

		sealed record IdentityPass(JsonNode? Config) : TravelPackage("fixture", "{}")
		{
			public override IReadOnlyList<Facet> Facets => Array.Empty<Facet>();
			public override IReadOnlyList<DeclaredLeg> Legs => new[] { new DeclaredLeg("deploy", "deploy", Array.Empty<string>(), Config) };
		}

		sealed class Fixture
		{
			public string Root { get; } = Path.Combine(Path.GetTempPath(), $"onboard-identity-{Guid.NewGuid():N}");
			public ToolsBoundary Tools { get; } = new ToolsBoundary();
			public CapturingLogger<OnboardInputPreparation> Logger { get; } = new CapturingLogger<OnboardInputPreparation>();
			public OnboardInputPreparation Inputs { get; }

			public Fixture(string? settingsPin = null)
			{
				JsonConfig<UnrealOnboardSettings> settings = new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Root, "unused-settings.json")));
				settings.Current.DeployToolId = "deploy-tool-windows";
				settings.Current.DeployToolPinnedDeploymentId = settingsPin;
				EmptyP4WorkspaceProvider workspaces = new EmptyP4WorkspaceProvider();
				DeployLeg executor = new DeployLeg(workspaces, Tools, new UnusedProcessRunner(), new UnattendedDeployResources());
				Inputs = new OnboardInputPreparation(() => LegRegistry.Build(new[] { executor }), workspaces, settings,
					new EmptyPerforceEnvironment(), Tools, Logger, () => Array.Empty<OnboardDrive>());
			}

			public OnboardInputDraft Draft(string? config) => new OnboardInputDraft(new IdentityPass(config == null ? null : JsonNode.Parse(config)))
			{
				Values = new Dictionary<string, string?>
				{
					[OnboardInputNames.Port] = "ssl:fixture:1666",
					[OnboardInputNames.User] = "fixture-user",
					[OnboardInputNames.Client] = "fixture-client",
					[OnboardInputNames.Root] = Root,
				},
			};
		}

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

		sealed class ToolsBoundary : IHordeToolService
		{
			public List<(string ToolId, string? Pin)> Checks { get; } = new List<(string, string?)>();
			public int Provisions { get; private set; }
			public Task CheckAvailabilityAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
			{
				Checks.Add((toolId, pinnedDeploymentId));
				return Task.CompletedTask;
			}
			public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
			{
				Provisions++;
				throw new NotSupportedException();
			}
			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct) => throw new NotSupportedException();
			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
		}

		sealed class UnusedProcessRunner : IProcessRunner
		{
			public void Start(ILaunchBlock launch) => throw new NotSupportedException();
			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => throw new NotSupportedException();
		}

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
	}
}
