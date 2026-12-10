// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class NativePluginToolExtensionTests
	{
		const string Installed = """[{"id":"sample@fixture","version":"1.0.0"}]""";
		const string CodexInstalled = """{"installed":[{"pluginId":"sample@fixture","version":"1.0.0","installed":true,"enabled":true}],"available":[]}""";
		const string Registered = """[{"name":"fixture","source":"approved-source"}]""";
		const string CacheBackupDenied = "Failed to upgrade marketplace `fixture`: failed to refresh plugin cache for other@fixture: failed to back up plugin cache entry: Access is denied. (os error 5)";

		[Fact]
		public async Task CodexInventoryUsesInstalledEntriesAndTheNativePluginIdentity()
		{
			Runner runner = new Runner();
			runner.Add(CodexInstalled);
			ConfiguredToolExtensionProvider provider = Provider(runner, CodexAdapter());

			Assert.Equal(ToolExtensionStateKind.Installed, (await provider.GetStateAsync(Package(), CancellationToken.None)).Kind);
		}

		[Fact]
		public async Task AnAvailableCodexPluginIsNotReportedAsInstalled()
		{
			Runner runner = new Runner();
			runner.Add("""{"installed":[],"available":[{"pluginId":"sample@fixture","version":"1.0.0","enabled":true}]}""");

			Assert.Equal(ToolExtensionStateKind.NotInstalled, (await Provider(runner, CodexAdapter()).GetStateAsync(Package(), CancellationToken.None)).Kind);
		}

		[Theory]
		[InlineData("{}")]
		[InlineData("{\"installed\":{}}")]
		[InlineData("[]")]
		public async Task AChangedNativeInventoryShapeIsUnknown(string output)
		{
			Runner runner = new Runner();
			runner.Add(output);

			Assert.Equal(ToolExtensionStateKind.Unknown, (await Provider(runner, CodexAdapter()).GetStateAsync(Package(), CancellationToken.None)).Kind);
		}

		[Theory]
		[InlineData("fixture", true, (int)ToolExtensionStateKind.Installed)]
		[InlineData("other-marketplace", true, (int)ToolExtensionStateKind.NotInstalled)]
		[InlineData("fixture", false, (int)ToolExtensionStateKind.NotInstalled)]
		public async Task CopilotInventoryRequiresTheSelectedMarketplaceAndEnabledState(string marketplace, bool enabled, int expected)
		{
			Runner runner = new Runner();
			runner.Add($"[{{\"name\":\"sample\",\"marketplace\":\"{marketplace}\",\"version\":\"1.0.0\",\"enabled\":{enabled.ToString().ToLowerInvariant()}}}]");
			ToolExtensionHostAdapterDeploySettings adapter = Adapter();
			adapter.Query!.IdProperty = "name";
			adapter.Query.IdTemplate = "$(id)";
			adapter.Query.MatchProperties["marketplace"] = "$(marketplace)";
			adapter.Query.MatchProperties["enabled"] = "true";

			Assert.Equal((ToolExtensionStateKind)expected, (await Provider(runner, adapter).GetStateAsync(Package(), CancellationToken.None)).Kind);
		}

		[Theory]
		[InlineData("@studio/sample", "@studio/sample@1.0.0", "global", (int)ToolExtensionStateKind.Installed)]
		[InlineData("@studio/sample", "@studio/sample@0.9.0", "global", (int)ToolExtensionStateKind.UpdateAvailable)]
		[InlineData("sample", "sample@1.0.0", "project", (int)ToolExtensionStateKind.NotInstalled)]
		public async Task OpenCodeInventoryChecksTheNpmVersionAndGlobalScope(string id, string spec, string scope, int expected)
		{
			Runner runner = new Runner();
			runner.Add($"{{\"plugin_origins\":[{{\"spec\":\"{spec}\",\"scope\":\"{scope}\"}}]}}");
			ToolExtensionHostAdapterDeploySettings adapter = Adapter();
			adapter.Query!.ArrayProperty = "plugin_origins";
			adapter.Query.IdProperty = "spec";
			adapter.Query.IdIncludesVersion = true;
			adapter.Query.IdTemplate = "$(id)";
			adapter.Query.VersionProperty = String.Empty;
			adapter.Query.MatchProperties["scope"] = "global";

			Assert.Equal((ToolExtensionStateKind)expected, (await Provider(runner, adapter).GetStateAsync(Package() with { Id = id }, CancellationToken.None)).Kind);
		}

		[Fact]
		public async Task AnAtSignInAnOpenCodeFileUrlIsNotAnNpmVersion()
		{
			Runner runner = new Runner();
			runner.Add("""{"plugin_origins":[{"spec":"file:C:/Temp/team@studio/plugin","scope":"global"}]}""");
			ToolExtensionHostAdapterDeploySettings adapter = Adapter();
			adapter.Query!.ArrayProperty = "plugin_origins";
			adapter.Query.IdProperty = "spec";
			adapter.Query.IdIncludesVersion = true;
			adapter.Query.IdTemplate = "$(id)";
			adapter.Query.VersionProperty = String.Empty;

			Assert.Equal(ToolExtensionStateKind.Installed, (await Provider(runner, adapter).GetStateAsync(Package() with { Id = "file:C:/Temp/team@studio/plugin", Version = null }, CancellationToken.None)).Kind);
		}

		[Fact]
		public async Task OpenCodePackageOptionsDoNotChangeTheNpmIdentity()
		{
			Runner runner = new Runner();
			runner.Add("""{"plugin_origins":[{"spec":["@studio/sample@1.0.0",{"setting":true}],"scope":"global"}]}""");
			ToolExtensionHostAdapterDeploySettings adapter = Adapter();
			adapter.Query!.ArrayProperty = "plugin_origins";
			adapter.Query.IdProperty = "spec";
			adapter.Query.IdIncludesVersion = true;
			adapter.Query.IdTemplate = "$(id)";
			adapter.Query.VersionProperty = String.Empty;
			adapter.Query.MatchProperties["scope"] = "global";

			Assert.Equal(ToolExtensionStateKind.Installed, (await Provider(runner, adapter).GetStateAsync(Package() with { Id = "@studio/sample" }, CancellationToken.None)).Kind);
		}

		[Fact]
		public async Task AnEmptyOpenCodeConfigurationCanOmitPluginOrigins()
		{
			Runner runner = new Runner();
			runner.Add("{}");
			ToolExtensionHostAdapterDeploySettings adapter = Adapter();
			adapter.Query!.ArrayProperty = "plugin_origins";
			adapter.Query.EmptyArrayFallbackProperty = "plugin";

			Assert.Equal(ToolExtensionStateKind.NotInstalled, (await Provider(runner, adapter).GetStateAsync(Package(), CancellationToken.None)).Kind);
		}

		[Fact]
		public async Task OpenCodePluginsWithoutOriginMetadataAreNotTreatedAsAnEmptyInstallation()
		{
			Runner runner = new Runner();
			runner.Add("""{"plugin":["sample@1.0.0"]}""");
			ToolExtensionHostAdapterDeploySettings adapter = Adapter();
			adapter.Query!.ArrayProperty = "plugin_origins";
			adapter.Query.EmptyArrayFallbackProperty = "plugin";

			Assert.Equal(ToolExtensionStateKind.Unknown, (await Provider(runner, adapter).GetStateAsync(Package(), CancellationToken.None)).Kind);
		}

		[Fact]
		public async Task ChangingTheInventoryArrayDoesNotReuseAnUnrelatedCachedResult()
		{
			Runner runner = new Runner();
			runner.Add(CodexInstalled);
			runner.Add("""{"other":[]}""");
			ToolExtensionHostAdapterDeploySettings adapter = CodexAdapter();
			ConfiguredToolExtensionProvider provider = Provider(runner, adapter);
			Assert.Equal(ToolExtensionStateKind.Installed, (await provider.GetStateAsync(Package(), CancellationToken.None)).Kind);
			adapter.Query!.ArrayProperty = "other";

			Assert.Equal(ToolExtensionStateKind.NotInstalled, (await provider.GetStateAsync(Package(), CancellationToken.None)).Kind);
			Assert.Equal(2, runner.Calls.Count);
		}

		[Fact]
		public async Task ARegisteredMarketplaceSkipsRegistrationAndStillVerifiesThePlugin()
		{
			Runner runner = new Runner();
			runner.Add(Registered);
			runner.Add();
			runner.Add(Installed);
			Store store = new Store();

			ToolExtensionInstallResult result = await Provider(runner, RegistrationAdapter(), store).InstallAsync(Package(), CancellationToken.None);

			Assert.True(result.Success, result.Message);
			Assert.DoesNotContain(runner.Calls, call => call.Arguments.SequenceEqual(new[] { "marketplace", "add" }));
			Assert.Equal(new[] { "plugin", "add", "sample@fixture" }, runner.Calls[1].Arguments);
			Assert.NotNull(store.Record);
		}

		[Theory]
		[InlineData("not JSON")]
		[InlineData("{}")]
		[InlineData("[{\"unexpected\":\"fixture\"}]")]
		public async Task AnUnverifiableMarketplaceStopsBeforeInstallation(string output)
		{
			Runner runner = new Runner();
			runner.Add(output);
			Store store = new Store();

			Assert.False((await Provider(runner, RegistrationAdapter(), store).InstallAsync(Package(), CancellationToken.None)).Success);
			Assert.Single(runner.Calls);
			Assert.Null(store.Record);
		}

		[Fact]
		public async Task ACopilotLocalMarketplaceSkipsRegistrationAfterVerifyingItsGitOrigin()
		{
			string directory = Path.Combine(TestDirectories.GetTempPath(), "CopilotMarketplace");
			Runner runner = new Runner();
			runner.Add(JsonSerializer.Serialize(new[] { new { name = "fixture", source = "Local: " + directory, isDefault = false } }));
			runner.Add("approved-source\n");
			runner.Add();
			runner.Add(Installed);
			ToolExtensionHostAdapterDeploySettings adapter = RegistrationAdapter();
			adapter.SkillAgent = "github-copilot";
			adapter.PreInstall[0].SkipIfQueryMatches!.MatchProperties["source"] = "URL: $(source)";
			Store store = new Store();

			ToolExtensionInstallResult result = await Provider(runner, adapter, store).InstallAsync(Package(), CancellationToken.None);

			Assert.True(result.Success, result.Message);
			Assert.Equal("git", runner.Calls[1].FileName);
			Assert.Equal(new[] { "-C", directory, "remote", "get-url", "origin" }, runner.Calls[1].Arguments);
			Assert.DoesNotContain(runner.Calls, call => call.Arguments.SequenceEqual(new[] { "marketplace", "add" }));
			Assert.NotNull(store.Record);
		}

		[Theory]
		[InlineData("different-source", 0)]
		[InlineData("APPROVED-SOURCE", 0)]
		[InlineData("", 1)]
		public async Task AnUnverifiedCopilotLocalMarketplaceStopsBeforeInstallation(string origin, int exitCode)
		{
			string directory = Path.Combine(TestDirectories.GetTempPath(), "CopilotMarketplace");
			Runner runner = new Runner();
			runner.Add(JsonSerializer.Serialize(new[] { new { name = "fixture", source = "Local: " + directory, isDefault = false } }));
			runner.Add(origin, exitCode);
			ToolExtensionHostAdapterDeploySettings adapter = RegistrationAdapter();
			adapter.SkillAgent = "github-copilot";
			adapter.PreInstall[0].SkipIfQueryMatches!.MatchProperties["source"] = "URL: $(source)";
			Store store = new Store();

			ToolExtensionInstallResult result = await Provider(runner, adapter, store).InstallAsync(Package(), CancellationToken.None);

			Assert.False(result.Success);
			Assert.Contains("marketplace", result.Message, StringComparison.OrdinalIgnoreCase);
			Assert.Equal(2, runner.Calls.Count);
			Assert.Equal("git", runner.Calls[1].FileName);
			Assert.Null(store.Record);
		}

		[Theory]
		[InlineData("different-source")]
		[InlineData("APPROVED-SOURCE")]
		public async Task AConflictingMarketplaceSourceDoesNotBypassRegistrationFailure(string source)
		{
			Runner runner = new Runner();
			string otherSource = $"[{{\"name\":\"fixture\",\"source\":\"{source}\"}}]";
			runner.Add(otherSource);
			runner.Add(exitCode: 1);
			runner.Add(otherSource);
			Store store = new Store();

			ToolExtensionInstallResult result = await Provider(runner, RegistrationAdapter(), store).InstallAsync(Package(), CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal(1, result.ExitCode);
			Assert.DoesNotContain(runner.Calls, call => call.Arguments.Contains("sample@fixture"));
			Assert.Null(store.Record);
		}

		[Fact]
		public async Task AConcurrentRegistrationIsAcceptedOnlyAfterItsSourceIsVerified()
		{
			Runner runner = new Runner();
			runner.Add("[]");
			runner.Add(exitCode: 1);
			runner.Add(Registered);
			runner.Add();
			runner.Add(Installed);

			ToolExtensionInstallResult result = await Provider(runner, RegistrationAdapter()).InstallAsync(Package(), CancellationToken.None);

			Assert.True(result.Success, result.Message);
			Assert.Equal(5, runner.Calls.Count);
		}

		[Fact]
		public async Task AFailedNativeInstallDoesNotFallBackToPartialSkillsOrCreateARecord()
		{
			Runner runner = new Runner();
			runner.Add(exitCode: 2);
			Store store = new Store();

			Assert.False((await Provider(runner, Adapter(), store).InstallAsync(Package(), CancellationToken.None)).Success);
			Assert.Single(runner.Calls);
			Assert.Null(store.Record);
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(true, false)]
		[InlineData(false, true)]
		[InlineData(true, true)]
		public async Task CodexCacheBackupFailureKeepsTheFailureAndExplainsHowToRetry(bool prerequisite, bool standardOutput)
		{
			Runner runner = new Runner();
			runner.Add(output: standardOutput ? CacheBackupDenied : String.Empty, exitCode: 1, error: standardOutput ? String.Empty : CacheBackupDenied);
			ToolExtensionHostAdapterDeploySettings adapter = CodexAdapter();
			if (prerequisite)
			{
				adapter.PreInstall.Add(new ToolExtensionCommandDeploySettings { Arguments = new List<string> { "plugin", "marketplace", "upgrade", "fixture" } });
			}
			Store store = new Store();

			ToolExtensionInstallResult result = await Provider(runner, adapter, store).InstallAsync(Package(), CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal(1, result.ExitCode);
			Assert.Equal(ToolboxTelemetryErrorKind.ProcessFailed, result.ErrorKind);
			Assert.Contains(CacheBackupDenied, result.Message, StringComparison.Ordinal);
			Assert.Contains("fully close Codex", result.Message, StringComparison.Ordinal);
			Assert.Contains("retry", result.Message, StringComparison.OrdinalIgnoreCase);
			Assert.Null(store.Record);
			Assert.Single(runner.Calls);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task OtherHostsAndPermissionFailuresRetainTheirOriginalDetails(bool codex)
		{
			string details = codex ? "Git fetch failed: Access is denied. (os error 5)" : CacheBackupDenied;
			Runner runner = new Runner();
			runner.Add(exitCode: 1, error: details);

			ToolExtensionInstallResult result = await Provider(runner, codex ? CodexAdapter() : Adapter()).InstallAsync(Package(), CancellationToken.None);

			Assert.False(result.Success);
			Assert.Contains(details, result.Message, StringComparison.Ordinal);
			Assert.DoesNotContain("close Codex", result.Message, StringComparison.Ordinal);
		}

		[Theory]
		[InlineData(null)]
		[InlineData("")]
		[InlineData(" ")]
		public async Task AnUnversionedPackageCannotSkipAVersionDependentPrerequisite(string? version)
		{
			Runner runner = new Runner();
			runner.Add();
			runner.Add();
			runner.Add(CodexInstalled);
			ToolExtensionHostAdapterDeploySettings adapter = CodexAdapter();
			adapter.PreInstall.Add(new ToolExtensionCommandDeploySettings
			{
				Arguments = new List<string> { "plugin", "marketplace", "upgrade", "fixture" },
				SkipIfQueryMatches = new ToolExtensionCommandDeploySettings
				{
					Arguments = new List<string> { "plugin", "list", "--available", "--json" },
					Parser = "jsonArray", ArrayProperty = "available", IdProperty = "pluginId", IdTemplate = "$(installTarget)",
					MatchProperties = new Dictionary<string, string> { ["version"] = "$(version)" },
				},
			});

			ToolExtensionInstallResult result = await Provider(runner, adapter).InstallAsync(Package() with { Version = version }, CancellationToken.None);

			Assert.True(result.Success, result.Message);
			Assert.Contains(runner.Calls, call => call.Arguments.SequenceEqual(new[] { "plugin", "marketplace", "upgrade", "fixture" }));
			Assert.DoesNotContain(runner.Calls, call => call.Arguments.Contains("--available"));
		}

		[Fact]
		public async Task AZeroInstallExitCodeStillRequiresNativeInventoryVerification()
		{
			Runner runner = new Runner();
			runner.Add();
			runner.Add("""{"installed":[],"available":[]}""");
			Store store = new Store();

			Assert.False((await Provider(runner, CodexAdapter(), store).InstallAsync(Package(), CancellationToken.None)).Success);
			Assert.Null(store.Record);
		}

		[Fact]
		public async Task TheConfiguredWorkingDirectoryAndBatchQuotingReachTheProcessRunner()
		{
			Runner runner = new Runner();
			runner.Add();
			runner.Add(Installed);
			ToolExtensionHostAdapterDeploySettings adapter = Adapter();
			adapter.WorkingDirectory = "$(userProfile)";
			adapter.Commands[0].UseNativeBatchArgumentQuoting = true;

			Assert.True((await Provider(runner, adapter).InstallAsync(Package(), CancellationToken.None)).Success);
			Assert.All(runner.Calls, call =>
			{
				Assert.Equal(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), call.Options.WorkingDirectory);
				Assert.True(call.Options.UseNativeBatchArgumentQuoting);
			});
		}

		[Fact]
		public async Task AnInvalidWorkingDirectoryDoesNotStartAProcess()
		{
			Runner runner = new Runner();
			ToolExtensionHostAdapterDeploySettings adapter = Adapter();
			adapter.WorkingDirectory = "relative-directory";

			Assert.False((await Provider(runner, adapter).InstallAsync(Package(), CancellationToken.None)).Success);
			Assert.Empty(runner.Calls);
		}

		[Fact]
		public void ASeparateNativeRecordPreservesTheExistingSkillRecord()
		{
			string root = Path.Combine(TestDirectories.GetTempPath(), $"NativePluginRecords-{Guid.NewGuid():N}");
			Directory.CreateDirectory(root);
			try
			{
				JsonToolExtensionInstallStateStore store = new JsonToolExtensionInstallStateStore(new FileReference(Path.Combine(root, "records.json")));
				ToolExtensionInfo skills = Package() with { Kind = "skillPackage", SourceName = "fixture-skills" };
				store.SetRecord(skills, new ToolExtensionInstallRecord { Version = "0.9.0", SkillNames = new[] { "existing" } });
				store.SetRecord(Package(), new ToolExtensionInstallRecord { Version = "1.0.0" });

				Assert.Equal("0.9.0", store.GetRecord(skills)!.Version);
				Assert.Equal(new[] { "existing" }, store.GetRecord(skills)!.SkillNames);
				store.RemoveRecord(Package());
				Assert.NotNull(store.GetRecord(skills));
			}
			finally
			{
				Directory.Delete(root, true);
			}
		}

		static ToolExtensionInfo Package() => new ToolExtensionInfo { Host = "native", Kind = "agentPlugin", Id = "sample", Version = "1.0.0", Management = "install" };

		static ConfiguredToolExtensionProvider Provider(Runner runner, ToolExtensionHostAdapterDeploySettings adapter, Store? store = null)
			=> new ConfiguredToolExtensionProvider(runner, store ?? new Store(), new[] { new ToolExtensionHostInfo { Host = "native", Adapter = adapter } },
				NullLogger<ConfiguredToolExtensionProvider>.Instance, TimeSpan.FromSeconds(30), TimeSpan.FromSeconds(30));

		static ToolExtensionHostAdapterDeploySettings Adapter() => new ToolExtensionHostAdapterDeploySettings
		{
			Type = "command",
			SupportedKinds = new List<string> { "agentPlugin" },
			Commands = new List<ToolExtensionCommandCandidateDeploySettings> { new ToolExtensionCommandCandidateDeploySettings { FileName = "native-host" } },
			Parameters = new Dictionary<string, string> { ["marketplace"] = "fixture", ["source"] = "approved-source" },
			InstallTargets = new List<ToolExtensionInstallTargetDeploySettings> { new ToolExtensionInstallTargetDeploySettings { Kind = "agentPlugin", Template = "$(id)@$(marketplace)" } },
			Query = new ToolExtensionCommandDeploySettings { Arguments = new List<string> { "plugin", "list", "--json" }, Parser = "jsonArray", IdTemplate = "$(installTarget)" },
			Install = new ToolExtensionCommandDeploySettings { Arguments = new List<string> { "plugin", "add", "$(installTarget)" } },
		};

		static ToolExtensionHostAdapterDeploySettings CodexAdapter()
		{
			ToolExtensionHostAdapterDeploySettings adapter = Adapter();
			adapter.SkillAgent = "codex";
			adapter.Query!.ArrayProperty = "installed";
			adapter.Query.IdProperty = "pluginId";
			adapter.Query.MatchProperties["enabled"] = "true";
			return adapter;
		}

		static ToolExtensionHostAdapterDeploySettings RegistrationAdapter()
		{
			ToolExtensionHostAdapterDeploySettings adapter = Adapter();
			adapter.PreInstall.Add(new ToolExtensionCommandDeploySettings
			{
				Arguments = new List<string> { "marketplace", "add" },
				SkipIfQueryMatches = new ToolExtensionCommandDeploySettings
				{
					Arguments = new List<string> { "marketplace", "list", "--json" }, Parser = "jsonArray", IdProperty = "name", IdTemplate = "$(marketplace)",
					MatchProperties = new Dictionary<string, string> { ["source"] = "$(source)" },
				},
			});
			return adapter;
		}

		sealed record Call(string FileName, IReadOnlyList<string> Arguments, ToolExtensionProcessOptions Options);

		sealed class Runner : IToolExtensionProcessRunner
		{
			public List<Call> Calls { get; } = new List<Call>();
			readonly Queue<ToolExtensionProcessResult> _results = new Queue<ToolExtensionProcessResult>();
			public void Add(string output = "", int exitCode = 0, string error = "") => _results.Enqueue(new ToolExtensionProcessResult(exitCode, true, null, output, error));
			public Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, CancellationToken cancellationToken)
				=> RunAsync(fileName, arguments, new ToolExtensionProcessOptions(), cancellationToken);
			public Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, bool useNativeBatchArgumentQuoting, CancellationToken cancellationToken)
				=> RunAsync(fileName, arguments, new ToolExtensionProcessOptions { UseNativeBatchArgumentQuoting = useNativeBatchArgumentQuoting }, cancellationToken);
			public Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, ToolExtensionProcessOptions options, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				Calls.Add(new Call(fileName, arguments.ToArray(), options));
				return Task.FromResult(_results.Dequeue());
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
