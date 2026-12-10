// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public sealed class ToolExtensionAuthenticationTests
	{
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task AnExplicitSignInResumesTheSameOperationWithVerifiedInventory(bool update)
		{
			Fixture fixture = new Fixture(update);
			ToolExtensionInstallResult required = update
				? await fixture.Manager.UpdateAsync(fixture.Extension, CancellationToken.None)
				: await fixture.Manager.InstallAsync(fixture.Extension, CancellationToken.None);

			Assert.False(required.Success);
			Assert.Equal("Studio", required.AuthenticationDisplayName);
			Assert.Equal(0, fixture.Authentication.InteractiveCalls);
			Assert.Empty(fixture.Runner.Calls);
			Assert.Null(fixture.Store.Record);

			Assert.True((await fixture.Manager.SignInAsync(fixture.Extension, CancellationToken.None)).Success);
			ToolExtensionInstallResult installed = update
				? await fixture.Manager.UpdateAsync(fixture.Extension, CancellationToken.None)
				: await fixture.Manager.InstallAsync(fixture.Extension, CancellationToken.None);

			Assert.True(installed.Success, installed.Message);
			Assert.Equal(1, fixture.Authentication.InteractiveCalls);
			Assert.Equal("1.0.0", fixture.Store.Record?.Version);
			Assert.Contains(fixture.Runner.Calls, call => call.Arguments[0] == (update ? "update" : "install"));
			Assert.DoesNotContain(fixture.Runner.Calls, call => call.Arguments[0] == (update ? "install" : "update"));
			Assert.All(fixture.Runner.Calls.Where(call => call.Arguments[0] != "list"), call =>
			{
				Assert.Contains("fixture-secret", call.Options.SensitiveValues);
				Assert.DoesNotContain(call.Arguments, argument => argument.Contains("fixture-secret", StringComparison.Ordinal));
			});
		}

		[Fact]
		public async Task AValidSessionNeedsNoInteractiveSignIn()
		{
			Fixture fixture = new Fixture();
			fixture.Authentication.SignedIn = true;

			Assert.True((await fixture.Manager.InstallAsync(fixture.Extension, CancellationToken.None)).Success);
			Assert.Equal(1, fixture.Authentication.SilentCalls);
			Assert.Equal(0, fixture.Authentication.InteractiveCalls);
		}

		[Fact]
		public async Task BackgroundInventoryAndRemovalDoNotRequestCredentials()
		{
			Fixture fixture = new Fixture(installed: true);

			Assert.Equal(ToolExtensionStateKind.Installed, (await fixture.Manager.GetStateAsync(fixture.Extension, CancellationToken.None)).Kind);
			Assert.True((await fixture.Manager.UninstallAsync(fixture.Extension, CancellationToken.None)).Success);
			Assert.Equal(0, fixture.Authentication.SilentCalls);
			Assert.Equal(0, fixture.Authentication.InteractiveCalls);
			Assert.All(fixture.Runner.Calls, call => Assert.Empty(call.Options.GitConfiguration));
		}

		[Fact]
		public async Task OtherSourcesRetainTheirExistingCommandFlow()
		{
			Fixture fixture = new Fixture();
			fixture.Authentication.HandlesSource = false;

			Assert.True((await fixture.Manager.InstallAsync(fixture.Extension, CancellationToken.None)).Success);
			Assert.Equal(0, fixture.Authentication.SilentCalls);
			Assert.Equal(0, fixture.Authentication.InteractiveCalls);
			Assert.All(fixture.Runner.Calls, call => Assert.Empty(call.Options.GitConfiguration));
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void TheActionButtonOffersSignInAndKeepsThePendingActionAcrossRefresh(bool update)
		{
			Fixture fixture = new Fixture(update);
			using ToolExtensionItemViewModel viewModel = new ToolExtensionItemViewModel(fixture.Extension, fixture.Manager);

			if (update)
			{
				viewModel.UpdateAsync();
			}
			else
			{
				viewModel.InstallAsync();
			}
			Assert.Equal("Sign-in required", viewModel.StatusText);
			Assert.Equal("Sign in to Studio", viewModel.ActionText);
			Assert.Equal("Sign in to Studio", viewModel.AccessibleActionName);
			Assert.Equal(update, viewModel.MatchesInstalledFilter);
			Assert.True(viewModel.IsActionEnabled);
			viewModel.RefreshStatusFromSharedCache();
			viewModel.EnsureStateRefreshStarted();
			Assert.Equal("Sign in to Studio", viewModel.ActionText);

			viewModel.InstallAsync();

			Assert.Equal("Installed", viewModel.StatusText);
			Assert.False(viewModel.ShowActionProgress);
			Assert.Equal(1, fixture.Authentication.InteractiveCalls);
			Assert.Contains(fixture.Runner.Calls, call => call.Arguments[0] == (update ? "update" : "install"));
			Assert.NotNull(fixture.Store.Record);
		}

		[AvaloniaTheory]
		[InlineData(true)]
		[InlineData(false)]
		public void CancelledOrFailedSignInPreservesTheUpdateForRetry(bool cancel)
		{
			Fixture fixture = new Fixture(installed: true);
			using ToolExtensionItemViewModel viewModel = new ToolExtensionItemViewModel(fixture.Extension, fixture.Manager);
			viewModel.UpdateAsync();
			fixture.Authentication.SignInError = cancel ? new OperationCanceledException() : new InvalidOperationException("Account access denied.");

			viewModel.InstallAsync();

			Assert.Equal(cancel ? "Sign-in cancelled" : "Sign-in failed", viewModel.StatusText);
			Assert.Equal("Sign in to Studio", viewModel.ActionText);
			Assert.True(viewModel.MatchesInstalledFilter);
			Assert.True(viewModel.IsActionEnabled);
			Assert.False(viewModel.ShowActionProgress);
			Assert.Empty(fixture.Runner.Calls);
			Assert.Null(fixture.Store.Record);
			fixture.Authentication.SignInError = null;

			viewModel.InstallAsync();

			Assert.Equal("Installed", viewModel.StatusText);
			Assert.Single(fixture.Runner.Calls.Where(call => call.Arguments[0] == "update"));
			Assert.DoesNotContain(fixture.Runner.Calls, call => call.Arguments[0] == "install");
		}

		[Fact]
		public async Task ChildGitConfigurationIsScopedAndPreservesInheritedEntries()
		{
			ToolExtensionProcessRunner runner = new ToolExtensionProcessRunner(NullLogger<ToolExtensionProcessRunner>.Instance);
			string[] variables = new[] { "GIT_CONFIG_COUNT", "GIT_CONFIG_KEY_0", "GIT_CONFIG_VALUE_0", "GIT_CONFIG_KEY_1", "GIT_CONFIG_VALUE_1" };
			Dictionary<string, string?> originalVariables = variables.ToDictionary(name => name, Environment.GetEnvironmentVariable, StringComparer.Ordinal);
			ToolExtensionProcessOptions options = new ToolExtensionProcessOptions
			{
				Environment = new Dictionary<string, string?>
				{
					["GIT_CONFIG_COUNT"] = "1", ["GIT_CONFIG_KEY_0"] = "toolbox.fixture", ["GIT_CONFIG_VALUE_0"] = "preserved",
					["GIT_CONFIG_NOSYSTEM"] = "1", ["GIT_CONFIG_GLOBAL"] = Path.Combine(TestDirectories.GetTempPath(), "toolbox-auth-missing-global-config"),
				},
				GitConfiguration = new[] { new KeyValuePair<string, string>("http.https://fixture.invalid/git/.extraHeader", "Authorization: Bearer fixture-secret") },
				SensitiveValues = new[] { "fixture-secret" },
			};

			string executable = OperatingSystem.IsWindows() ? "powershell.exe" : "/bin/sh";
			string[] arguments = OperatingSystem.IsWindows()
				? new[] { "-NoProfile", "-NonInteractive", "-Command", "[Console]::Out.WriteLine($env:GIT_CONFIG_COUNT); [Console]::Out.WriteLine($env:GIT_CONFIG_KEY_0); [Console]::Out.WriteLine($env:GIT_CONFIG_VALUE_0); [Console]::Out.WriteLine($env:GIT_CONFIG_KEY_1); [Console]::Out.WriteLine($env:GIT_CONFIG_VALUE_1)" }
				: new[] { "-c", "printf '%s\\n' \"$GIT_CONFIG_COUNT\" \"$GIT_CONFIG_KEY_0\" \"$GIT_CONFIG_VALUE_0\" \"$GIT_CONFIG_KEY_1\" \"$GIT_CONFIG_VALUE_1\"" };
			ToolExtensionProcessResult result = await runner.RunAsync(executable, arguments, options, CancellationToken.None);

			Assert.True(result.Started, result.StartErrorMessage);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal(new[] { "2", "toolbox.fixture", "preserved", "http.https://fixture.invalid/git/.extraHeader", "Authorization: Bearer [redacted]" },
				result.StandardOutput.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries));
			Assert.Empty(result.StandardError);
			foreach ((string name, string? value) in originalVariables)
			{
				Assert.True(String.Equals(value, Environment.GetEnvironmentVariable(name), StringComparison.Ordinal), $"Parent environment variable {name} was changed.");
			}
		}

		[Theory]
		[InlineData("-1")]
		[InlineData("invalid")]
		[InlineData("2147483647")]
		public void InvalidInheritedGitConfigurationFailsBeforeExecution(string count)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo();
			startInfo.Environment["GIT_CONFIG_COUNT"] = count;
			ToolExtensionProcessOptions options = new ToolExtensionProcessOptions
			{
				GitConfiguration = new[] { new KeyValuePair<string, string>("http.https://fixture.invalid/git/.extraHeader", "Authorization: Bearer fixture-secret") },
			};

			InvalidDataException error = Assert.Throws<InvalidDataException>(() => ToolExtensionProcessRunner.ApplyOptions(startInfo, options));
			Assert.DoesNotContain("fixture-secret", error.Message, StringComparison.Ordinal);
		}

		[Fact]
		public async Task BothChildOutputStreamsRedactCredentialsOnFailure()
		{
			ToolExtensionProcessRunner runner = new ToolExtensionProcessRunner(NullLogger<ToolExtensionProcessRunner>.Instance);
			ToolExtensionProcessOptions options = new ToolExtensionProcessOptions
			{
				Environment = new Dictionary<string, string?> { ["TOOLBOX_AUTH_TEST_SECRET"] = "fixture-secret" },
				SensitiveValues = new[] { "fixture-secret" },
			};
			string executable = OperatingSystem.IsWindows() ? "powershell.exe" : "/bin/sh";
			string[] arguments = OperatingSystem.IsWindows()
				? new[] { "-NoProfile", "-NonInteractive", "-Command", "[Console]::Out.WriteLine($env:TOOLBOX_AUTH_TEST_SECRET); [Console]::Error.WriteLine($env:TOOLBOX_AUTH_TEST_SECRET); exit 5" }
				: new[] { "-c", "printf '%s\\n' \"$TOOLBOX_AUTH_TEST_SECRET\"; printf '%s\\n' \"$TOOLBOX_AUTH_TEST_SECRET\" >&2; exit 5" };

			ToolExtensionProcessResult result = await runner.RunAsync(executable, arguments, options, CancellationToken.None);

			Assert.True(result.Started, result.StartErrorMessage);
			Assert.Equal(5, result.ExitCode);
			Assert.Equal("[redacted]", result.StandardOutput.Trim());
			Assert.Equal("[redacted]", result.StandardError.Trim());
		}

		sealed class Fixture
		{
			public ToolExtensionInfo Extension { get; } = new ToolExtensionInfo { Host = "native", Kind = "agentPlugin", Id = "sample", DisplayName = "Sample", Version = "1.0.0", Management = "install" };
			public Authentication Authentication { get; } = new Authentication();
			public Runner Runner { get; }
			public Store Store { get; } = new Store();
			public ToolExtensionManager Manager { get; }

			public Fixture(bool installed = false)
			{
				Runner = new Runner { Installed = installed };
				ToolExtensionHostInfo host = new ToolExtensionHostInfo
				{
					Host = "native", DisplayName = "Native Agent",
					Adapter = new ToolExtensionHostAdapterDeploySettings
					{
						Type = "command", SupportedKinds = new List<string> { "agentPlugin" },
						Commands = new List<ToolExtensionCommandCandidateDeploySettings> { new ToolExtensionCommandCandidateDeploySettings { FileName = "fixture-host" } },
						InstallTargets = new List<ToolExtensionInstallTargetDeploySettings> { new ToolExtensionInstallTargetDeploySettings { Kind = "agentPlugin", Template = "$(id)" } },
						PreInstall = new List<ToolExtensionCommandDeploySettings>
						{
							new ToolExtensionCommandDeploySettings { Arguments = new List<string> { "register" } },
							new ToolExtensionCommandDeploySettings { Arguments = new List<string> { "refresh" } },
						},
						Install = new ToolExtensionCommandDeploySettings { Arguments = new List<string> { "install", "$(installTarget)" } },
						Update = new ToolExtensionCommandDeploySettings { Arguments = new List<string> { "update", "$(installTarget)" } },
						Uninstall = new ToolExtensionCommandDeploySettings { Arguments = new List<string> { "remove", "$(installTarget)" } },
						Query = new ToolExtensionCommandDeploySettings { Arguments = new List<string> { "list" }, Parser = "jsonArray", IdTemplate = "$(id)" },
					},
				};
				ToolExtensionHostRegistry registry = new ToolExtensionHostRegistry(new[] { host });
				ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(Runner, Store, registry.Hosts,
					NullLogger<ConfiguredToolExtensionProvider>.Instance, TimeSpan.Zero, TimeSpan.FromSeconds(10), authentications: new[] { Authentication });
				Manager = new ToolExtensionManager(new[] { provider }, Runner, registry);
			}
		}

		sealed class Authentication : IToolExtensionAuthentication
		{
			public string DisplayName => "Studio";
			public bool HandlesSource { get; set; } = true;
			public bool SignedIn { get; set; }
			public Exception? SignInError { get; set; }
			public int SilentCalls { get; private set; }
			public int InteractiveCalls { get; private set; }
			public bool CanAuthenticate(ToolExtensionInfo extension) => HandlesSource;
			public Task<ToolExtensionProcessOptions?> GetProcessOptionsAsync(ToolExtensionInfo extension, bool allowInteractive, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (allowInteractive)
				{
					InteractiveCalls++;
					if (SignInError != null)
					{
						throw SignInError;
					}
					SignedIn = true;
				}
				else
				{
					SilentCalls++;
				}
				return Task.FromResult<ToolExtensionProcessOptions?>(SignedIn ? new ToolExtensionProcessOptions
				{
					GitConfiguration = new[] { new KeyValuePair<string, string>("http.https://fixture.invalid/git/.extraHeader", "Authorization: Bearer fixture-secret") },
					SensitiveValues = new[] { "fixture-secret" },
				} : null);
			}
		}

		sealed record Call(IReadOnlyList<string> Arguments, ToolExtensionProcessOptions Options);
		sealed class Runner : IToolExtensionProcessRunner
		{
			public bool Installed { get; set; }
			public List<Call> Calls { get; } = new List<Call>();
			public Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, CancellationToken cancellationToken)
				=> RunAsync(fileName, arguments, new ToolExtensionProcessOptions(), cancellationToken);
			public Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, ToolExtensionProcessOptions options, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				Calls.Add(new Call(arguments.ToArray(), options));
				if (arguments[0] is "install" or "update")
				{
					Installed = true;
				}
				if (arguments[0] == "remove")
				{
					Installed = false;
				}
				return Task.FromResult(new ToolExtensionProcessResult(0, true, null,
					arguments[0] == "list" && Installed ? """[{"id":"sample","version":"1.0.0"}]""" : "[]"));
			}
			public Task<ToolExtensionProcessResult> OpenUrlAsync(string url, CancellationToken cancellationToken) => throw new NotSupportedException();
		}

		sealed class Store : IToolExtensionInstallStateStore
		{
			public ToolExtensionInstallRecord? Record { get; private set; }
			public ToolExtensionInstallRecord? GetRecord(ToolExtensionInfo extension) => Record;
			public void SetRecord(ToolExtensionInfo extension, ToolExtensionInstallRecord record) => Record = record;
			public void RemoveRecord(ToolExtensionInfo extension) => Record = null;
		}
	}
}
