// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public sealed class GhSkillToolExtensionTests
	{
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void ManagedSkillInstallationRequiresTheOptionalHelperRegistration(bool registerHelper)
		{
			using Fixture fixture = new Fixture();
			ServiceCollection services = new ServiceCollection();
			services.AddSingleton<IToolExtensionProcessRunner>(fixture.Runner);
			services.AddSingleton<IToolExtensionInstallStateStore>(fixture.Store);
			services.AddSingleton<IReadOnlyList<ToolExtensionHostInfo>>(new[]
			{
				new ToolExtensionHostInfo
				{
					Host = "codex",
					Adapter = new ToolExtensionHostAdapterDeploySettings { SkillAgent = "codex", SupportedKinds = new List<string> { "skillPackage" } },
				},
			});
			services.AddSingleton<ILogger<ConfiguredToolExtensionProvider>>(NullLogger<ConfiguredToolExtensionProvider>.Instance);
			services.AddSingleton<ConfiguredToolExtensionProvider>();
			if (registerHelper)
			{
				services.AddSingleton<IManagedGhCli>(fixture.Runner);
			}
			using ServiceProvider provider = services.BuildServiceProvider();

			ConfiguredToolExtensionProvider extensions = provider.GetRequiredService<ConfiguredToolExtensionProvider>();

			Assert.Equal(registerHelper, extensions.CanInstall(fixture.Extension("codex")));
			Assert.Equal(registerHelper, extensions.CanUninstall(fixture.Extension("codex")));
			Assert.Empty(fixture.Runner.Calls);
			Assert.Null(fixture.Store.GetRecord(fixture.Extension("codex")));
		}

		[Theory]
		[InlineData("codex", ".agents/skills")]
		[InlineData("claude-code", ".claude/skills")]
		[InlineData("opencode", ".config/opencode/skills")]
		[InlineData("github-copilot", ".copilot/skills")]
		public async Task InstallationUsesThePrivateHelperAndTheSelectedAgentDirectory(string agent, string relative)
		{
			using Fixture fixture = new Fixture();
			ToolExtensionInfo extension = fixture.Extension(agent);
			ToolExtensionInstallResult result = await fixture.Provider(agent).InstallAsync(extension, CancellationToken.None);
			Assert.True(result.Success, result.Message);
			string root = Path.GetFullPath(Path.Combine(fixture.UserDirectory, relative));
			Assert.True(File.Exists(Path.Combine(root, "alpha", "SKILL.md")));
			Call install = Assert.Single(fixture.Runner.Calls.Where(call => call.Arguments[1] == "install"));
			Assert.Equal(fixture.Runner.ExecutablePath, install.FileName);
			Assert.Contains("--from-local", install.Arguments);
			Assert.Contains("--allow-hidden-dirs", install.Arguments);
			Assert.Equal(agent, ArgumentAfter(install.Arguments, "--agent"));
			Assert.Equal(fixture.SourceDirectory, install.Arguments[2]);
			Assert.Equal(root, Path.GetDirectoryName(ArgumentAfter(install.Arguments, "--dir")));
			Assert.Equal(ToolExtensionStateKind.Installed, (await fixture.Operations.GetStateAsync(extension, agent, CancellationToken.None)).Kind);
			Assert.Equal("1.0.0", fixture.Store.GetRecord(extension)!.Version);
		}

		[Fact]
		public async Task UserScopedClaudeSkillsHonorTheConfiguredDirectory()
		{
			using Fixture fixture = new Fixture();
			string configDirectory = Path.Combine(fixture.Root, "custom-claude");
			GhSkillToolExtensionOperations operations = new GhSkillToolExtensionOperations(fixture.Root, fixture.Runner, fixture.Runner,
				fixture.Store, NullLogger.Instance, fixture.UserDirectory,
				readEnvironmentVariable: variable => variable == "CLAUDE_CONFIG_DIR" ? configDirectory : null);
			ToolExtensionInfo extension = fixture.Extension("claude-code");

			ToolExtensionInstallResult result = await operations.InstallAsync(extension, "claude-code", CancellationToken.None);

			Assert.True(result.Success, result.Message);
			Assert.True(File.Exists(Path.Combine(configDirectory, "skills", "alpha", "SKILL.md")));
			Assert.False(Directory.Exists(Path.Combine(fixture.UserDirectory, ".claude")));
			Assert.Equal(ToolExtensionStateKind.Installed, (await operations.GetStateAsync(extension, "claude-code", CancellationToken.None)).Kind);
		}

		[Theory]
		[InlineData(null, "toolbox-unapproved::fixture", "toolbox-unapproved")]
		[InlineData("file:toolbox-unapproved", "toolbox-unapproved::fixture", "toolbox-unapproved")]
		[InlineData("https", "file:///toolbox-unavailable-fixture.git", "file")]
		public async Task PackageSourceCannotSelectAnUnapprovedGitRemoteHelper(string? inheritedProtocols, string sourceUrl, string protocol)
		{
			using Fixture fixture = new Fixture();
			ToolExtensionProcessRunner runner = new ToolExtensionProcessRunner(NullLogger<ToolExtensionProcessRunner>.Instance);
			ToolExtensionProcessResult probe = await runner.RunAsync("git", new[] { "--version" }, CancellationToken.None);
			Assert.SkipUnless(probe.Started, "This transport regression test requires Git.");
			Assert.Equal(0, probe.ExitCode);
			GhSkillToolExtensionOperations operations = new GhSkillToolExtensionOperations(fixture.Root, fixture.Runner, runner,
				fixture.Store, NullLogger.Instance, fixture.UserDirectory,
				readEnvironmentVariable: variable => variable == "GIT_ALLOW_PROTOCOL" ? inheritedProtocols : null);
			ToolExtensionInfo extension = fixture.Extension("codex") with
			{
				ToolDir = null,
				PackageSourceUrl = sourceUrl,
				PackageSourceRef = "main",
			};

			ToolExtensionInstallResult result = await operations.InstallAsync(extension, "codex", CancellationToken.None);

			Assert.False(result.Success);
			Assert.Contains($"transport '{protocol}' not allowed", result.Message);
			Assert.Empty(fixture.Runner.Calls);
			Assert.Null(fixture.Store.GetRecord(extension));
			Assert.False(Directory.Exists(fixture.Destination("codex")));
		}

		[Fact]
		public async Task AProjectDestinationDoesNotRequireAGitWorkspace()
		{
			using Fixture fixture = new Fixture();
			string project = Path.Combine(fixture.Root, "perforce-project");
			Directory.CreateDirectory(project);
			ToolExtensionInfo extension = fixture.Extension("codex") with
			{
				Parameters = new Dictionary<string, string> { ["scope"] = "project", ["projectRoot"] = project },
			};
			ToolExtensionInstallResult result = await fixture.Operations.InstallAsync(extension, "codex", CancellationToken.None);
			Assert.True(result.Success, result.Message);
			Assert.True(File.Exists(Path.Combine(project, ".agents", "skills", "alpha", "SKILL.md")));
			Assert.False(Directory.Exists(Path.Combine(project, ".git")));
			Assert.False(Directory.Exists(Path.Combine(fixture.UserDirectory, ".agents")));
		}

		[Fact]
		public async Task MissingProjectSelectionDoesNotInvokeTheHelperOrWriteSkills()
		{
			using Fixture fixture = new Fixture();
			ToolExtensionInfo extension = fixture.Extension("codex") with { Parameters = new Dictionary<string, string> { ["scope"] = "project" } };
			ToolExtensionInstallResult result = await fixture.Operations.InstallAsync(extension, "codex", CancellationToken.None);
			Assert.False(result.Success);
			Assert.Empty(fixture.Runner.Calls);
			Assert.False(Directory.Exists(Path.Combine(fixture.Root, "Dependencies")));
		}

		[Theory]
		[InlineData("hooks/hooks.json", null, "hooks")]
		[InlineData(".mcp.json", null, "MCP configuration")]
		[InlineData("commands/review.md", null, "commands")]
		[InlineData("agents/reviewer.md", null, "subagents")]
		[InlineData(null, "\"hooks\": \"./config/hooks.json\"", "hooks")]
		[InlineData(null, "\"mcpServers\": { \"fixture\": { \"command\": \"fixture-server\" } }", "MCP configuration")]
		[InlineData(null, "\"commands\": [\"./extra/review.md\"]", "commands")]
		[InlineData(null, "\"agents\": [\"./extra/reviewer.md\"]", "subagents")]
		[InlineData(null, "\"dependencies\": [\"helper-package\"]", "plugin dependencies")]
		public async Task APackageWithPartsBeyondSkillsIsRefusedInsteadOfPartlyInstalled(string? file, string? manifestProperty, string part)
		{
			using Fixture fixture = new Fixture();
			if (file != null)
			{
				fixture.WriteSource(file, "fixture");
			}
			if (manifestProperty != null)
			{
				fixture.WriteSource(".claude-plugin/plugin.json", $"{{ \"name\": \"test-package\", {manifestProperty} }}");
			}
			ToolExtensionInstallResult result = await fixture.Operations.InstallAsync(fixture.Extension("codex"), "codex", CancellationToken.None);
			Assert.False(result.Success);
			Assert.Contains(part, result.Message);
			Assert.Contains("Nothing was installed", result.Message);
			Assert.Empty(fixture.Runner.Calls);
			Assert.False(Directory.Exists(Path.Combine(fixture.Root, "Dependencies")));
			Assert.False(Directory.Exists(Path.Combine(fixture.Destination("codex"), "alpha")));
			Assert.Null(fixture.Store.GetRecord(fixture.Extension("codex")));
		}

		[Fact]
		public async Task AManifestThatDeclaresOnlySkillsDoesNotBlockInstallation()
		{
			using Fixture fixture = new Fixture();
			fixture.WriteSource(".claude-plugin/plugin.json", "{ \"name\": \"test-package\", \"version\": \"1.0.0\", \"skills\": \"./skills\", \"dependencies\": [] }");
			ToolExtensionInstallResult result = await fixture.Operations.InstallAsync(fixture.Extension("codex"), "codex", CancellationToken.None);
			Assert.True(result.Success, result.Message);
			Assert.True(File.Exists(Path.Combine(fixture.Destination("codex"), "alpha", "SKILL.md")));
		}

		[Fact]
		public async Task AnUnreadableManifestBlocksInstallationBecauseItsPartsAreUnknown()
		{
			using Fixture fixture = new Fixture();
			fixture.WriteSource(".claude-plugin/plugin.json", "{ \"name\": ");
			ToolExtensionInstallResult result = await fixture.Operations.InstallAsync(fixture.Extension("codex"), "codex", CancellationToken.None);
			Assert.False(result.Success);
			Assert.Empty(fixture.Runner.Calls);
			Assert.Null(fixture.Store.GetRecord(fixture.Extension("codex")));
		}

		[Fact]
		public async Task ConflictsAreCheckedForAllSkillsBeforePublishingAnyFiles()
		{
			using Fixture fixture = new Fixture();
			fixture.Runner.Files["beta/SKILL.md"] = "incoming beta";
			string existing = fixture.WriteInstalled("codex", "beta/SKILL.md", "developer content");
			ToolExtensionInstallResult result = await fixture.Operations.InstallAsync(fixture.Extension("codex"), "codex", CancellationToken.None);
			Assert.False(result.Success);
			Assert.Equal("developer content", await File.ReadAllTextAsync(existing));
			Assert.False(Directory.Exists(Path.Combine(fixture.Destination("codex"), "alpha")));
			Assert.Null(fixture.Store.GetRecord(fixture.Extension("codex")));
		}

		[Fact]
		public async Task MatchingExistingSkillsAreAdoptedWithoutRewritingFiles()
		{
			using Fixture fixture = new Fixture();
			string existing = fixture.WriteInstalled("codex", "alpha/SKILL.md", fixture.Runner.Files["alpha/SKILL.md"]);
			DateTime written = DateTime.UtcNow.AddDays(-2);
			File.SetLastWriteTimeUtc(existing, written);
			written = File.GetLastWriteTimeUtc(existing);
			ToolExtensionInstallResult result = await fixture.Operations.InstallAsync(fixture.Extension("codex"), "codex", CancellationToken.None);
			Assert.True(result.Success, result.Message);
			Assert.Contains("Adopted", result.Message);
			Assert.Equal(written, File.GetLastWriteTimeUtc(existing));
			Assert.NotNull(fixture.Store.GetRecord(fixture.Extension("codex")));
		}

		[Fact]
		public async Task UpdatingAnUnchangedInstallReplacesFilesAndRemovesObsoleteSkills()
		{
			using Fixture fixture = new Fixture();
			fixture.Runner.Files["obsolete/SKILL.md"] = "old skill";
			ToolExtensionInfo extension = fixture.Extension("codex");
			Assert.True((await fixture.Operations.InstallAsync(extension, "codex", CancellationToken.None)).Success);
			fixture.Runner.Files.Remove("obsolete/SKILL.md");
			fixture.Runner.Files["alpha/SKILL.md"] = "new skill release";
			ToolExtensionInfo next = extension with { Version = "2.0.0" };
			Assert.Equal(ToolExtensionStateKind.UpdateAvailable, (await fixture.Operations.GetStateAsync(next, "codex", CancellationToken.None)).Kind);
			ToolExtensionInstallResult result = await fixture.Provider("codex").UpdateAsync(next, CancellationToken.None);
			Assert.True(result.Success, result.Message);
			Assert.Equal("new skill release", await File.ReadAllTextAsync(Path.Combine(fixture.Destination("codex"), "alpha", "SKILL.md")));
			Assert.False(Directory.Exists(Path.Combine(fixture.Destination("codex"), "obsolete")));
			Assert.Equal("2.0.0", fixture.Store.GetRecord(next)!.Version);
		}

		[Fact]
		public async Task LocalChangesBlockUpdateAndRemovalWithoutLosingContent()
		{
			using Fixture fixture = new Fixture();
			ToolExtensionInfo extension = fixture.Extension("codex");
			Assert.True((await fixture.Operations.InstallAsync(extension, "codex", CancellationToken.None)).Success);
			string file = fixture.WriteInstalled("codex", "alpha/SKILL.md", "developer edit");
			fixture.WriteInstalled("codex", "alpha/notes.txt", "developer notes");
			Assert.Equal(ToolExtensionStateKind.Unknown, (await fixture.Operations.GetStateAsync(extension, "codex", CancellationToken.None)).Kind);
			Assert.False((await fixture.Operations.InstallAsync(extension with { Version = "2.0.0" }, "codex", CancellationToken.None)).Success);
			Assert.False((await fixture.Operations.UninstallAsync(extension, "codex", CancellationToken.None)).Success);
			Assert.Equal("developer edit", await File.ReadAllTextAsync(file));
			Assert.Equal("developer notes", await File.ReadAllTextAsync(Path.Combine(Path.GetDirectoryName(file)!, "notes.txt")));
			Assert.Equal("1.0.0", fixture.Store.GetRecord(extension)!.Version);
		}

		[Fact]
		public async Task MissingManagedFilesCanBeRepaired()
		{
			using Fixture fixture = new Fixture();
			fixture.Runner.Files["alpha/guide.txt"] = "reference";
			ToolExtensionInfo extension = fixture.Extension("codex");
			Assert.True((await fixture.Operations.InstallAsync(extension, "codex", CancellationToken.None)).Success);
			string missing = Path.Combine(fixture.Destination("codex"), "alpha", "guide.txt");
			File.Delete(missing);
			Assert.Equal(ToolExtensionStateKind.ReinstallAvailable, (await fixture.Operations.GetStateAsync(extension, "codex", CancellationToken.None)).Kind);
			ToolExtensionInstallResult repair = await fixture.Operations.InstallAsync(extension, "codex", CancellationToken.None);
			Assert.True(repair.Success, repair.Message);
			Assert.Equal("reference", await File.ReadAllTextAsync(missing));
		}

		[Fact]
		public async Task SourceChangesOfferReinstallationWithoutModifyingInstalledSkills()
		{
			using Fixture fixture = new Fixture();
			ToolExtensionInfo extension = fixture.Extension("codex");
			Assert.True((await fixture.Operations.InstallAsync(extension, "codex", CancellationToken.None)).Success);
			await File.WriteAllTextAsync(Path.Combine(fixture.SourceDirectory, "source-marker.txt"), "changed package content");
			Assert.Equal(ToolExtensionStateKind.ReinstallAvailable, (await fixture.Operations.GetStateAsync(extension, "codex", CancellationToken.None)).Kind);
			Assert.Equal("alpha original", await File.ReadAllTextAsync(Path.Combine(fixture.Destination("codex"), "alpha", "SKILL.md")));
		}

		[Fact]
		public async Task FailedVerificationRestoresThePreviousReleaseAndDoesNotRecordTheNewOne()
		{
			using Fixture fixture = new Fixture();
			ToolExtensionInfo extension = fixture.Extension("codex");
			Assert.True((await fixture.Operations.InstallAsync(extension, "codex", CancellationToken.None)).Success);
			fixture.Runner.Files["alpha/SKILL.md"] = "next release";
			fixture.Runner.FailInventory = true;
			ToolExtensionInstallResult result = await fixture.Operations.InstallAsync(extension with { Version = "2.0.0" }, "codex", CancellationToken.None);
			Assert.False(result.Success);
			Assert.Equal("alpha original", await File.ReadAllTextAsync(Path.Combine(fixture.Destination("codex"), "alpha", "SKILL.md")));
			Assert.Equal("1.0.0", fixture.Store.GetRecord(extension)!.Version);
			Assert.NotEmpty(Directory.GetDirectories(fixture.Destination("codex"), ".toolbox-*.staging"));
		}

		[Theory]
		[InlineData("not json")]
		[InlineData("{}")]
		[InlineData("[{\"skillName\":\"alpha\"}]")]
		public async Task MalformedNativeInventoryCannotRecordASuccessfulInstall(string json)
		{
			using Fixture fixture = new Fixture();
			fixture.Runner.InventoryJson = json;
			ToolExtensionInfo extension = fixture.Extension("codex");
			ToolExtensionInstallResult result = await fixture.Operations.InstallAsync(extension, "codex", CancellationToken.None);
			Assert.False(result.Success);
			Assert.Null(fixture.Store.GetRecord(extension));
			Assert.False(Directory.Exists(Path.Combine(fixture.Destination("codex"), "alpha")));
		}

		[Fact]
		public async Task CancellationDuringPreparationDoesNotChangeExistingSkillsOrRecordSuccess()
		{
			using Fixture fixture = new Fixture();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			fixture.Runner.AfterPreparation = cancellation.Cancel;
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => fixture.Operations.InstallAsync(fixture.Extension("codex"), "codex", cancellation.Token));
			Assert.False(Directory.Exists(Path.Combine(fixture.Destination("codex"), "alpha")));
			Assert.Null(fixture.Store.GetRecord(fixture.Extension("codex")));
			Assert.Empty(Directory.GetDirectories(fixture.Destination("codex"), ".toolbox-*.staging"));
		}

		[Fact]
		public async Task RemovalOnlyDeletesRecordedSkillsAndKeepsUnrelatedContent()
		{
			using Fixture fixture = new Fixture();
			ToolExtensionInfo extension = fixture.Extension("codex");
			Assert.True((await fixture.Operations.InstallAsync(extension, "codex", CancellationToken.None)).Success);
			string unrelated = fixture.WriteInstalled("codex", "unrelated/SKILL.md", "keep");
			ToolExtensionInstallResult result = await fixture.Provider("codex").UninstallAsync(extension, CancellationToken.None);
			Assert.True(result.Success, result.Message);
			Assert.False(Directory.Exists(Path.Combine(fixture.Destination("codex"), "alpha")));
			Assert.Equal("keep", await File.ReadAllTextAsync(unrelated));
			Assert.Null(fixture.Store.GetRecord(extension));
		}

		[Fact]
		public async Task SharedProjectSkillsRemainUntilTheirLastManagedInstallationIsRemoved()
		{
			using Fixture fixture = new Fixture();
			string project = Path.Combine(fixture.Root, "shared-project");
			Directory.CreateDirectory(project);
			Dictionary<string, string> parameters = new Dictionary<string, string> { ["scope"] = "project", ["projectRoot"] = project };
			ToolExtensionInfo codex = fixture.Extension("codex") with { Parameters = parameters };
			ToolExtensionInfo openCode = fixture.Extension("opencode") with { Parameters = parameters };
			Assert.True((await fixture.Operations.InstallAsync(codex, "codex", CancellationToken.None)).Success);
			Assert.True((await fixture.Operations.InstallAsync(openCode, "opencode", CancellationToken.None)).Success);
			fixture.Runner.Files["alpha/SKILL.md"] = "different release";
			Assert.False((await fixture.Operations.InstallAsync(codex with { Version = "2.0.0" }, "codex", CancellationToken.None)).Success);
			Assert.True((await fixture.Operations.UninstallAsync(codex, "codex", CancellationToken.None)).Success);
			string shared = Path.Combine(project, ".agents", "skills", "alpha", "SKILL.md");
			Assert.Equal("alpha original", await File.ReadAllTextAsync(shared));
			Assert.Equal(ToolExtensionStateKind.Installed, (await fixture.Operations.GetStateAsync(openCode, "opencode", CancellationToken.None)).Kind);
			Assert.True((await fixture.Operations.UninstallAsync(openCode, "opencode", CancellationToken.None)).Success);
			Assert.False(File.Exists(shared));
		}

		[AvaloniaFact]
		public void InstallDetailsDescribeSkillsWithoutExposingTheInstallerBeforeStartingAnyProcess()
		{
			using Fixture fixture = new Fixture();
			ConfiguredToolExtensionProvider provider = fixture.Provider("codex");
			ToolExtensionManager manager = new ToolExtensionManager(new[] { provider }, fixture.Runner, new ToolExtensionHostRegistry(Array.Empty<ToolExtensionHostInfo>()));
			using ToolExtensionItemViewModel viewModel = new ToolExtensionItemViewModel(fixture.Extension("codex"), manager);
			Assert.Contains("Skills only", viewModel.DetailText);
			Assert.DoesNotContain("GitHub CLI", viewModel.DetailText, StringComparison.OrdinalIgnoreCase);
			Assert.DoesNotContain("existing gh", viewModel.DetailText, StringComparison.OrdinalIgnoreCase);
			Assert.Empty(fixture.Runner.Calls);
		}

		[Fact]
		public async Task AConvertedCatalogEntryRetainsItsSelectedReleaseAndExplainsSkillOnlyCoverage()
		{
			using HttpClient client = new HttpClient(new JsonHandler());
			ToolExtensionHostRegistry hosts = new ToolExtensionHostRegistry(new[] { new ToolExtensionHostInfo { Host = "codex" } });
			PluginMarketplaceJsonToolExtensionSource source = new PluginMarketplaceJsonToolExtensionSource(
				new ToolExtensionSourceDeploySettings { Type = "pluginMarketplaceJson", Name = "skills", Host = "codex", Kind = "skillPackage", Url = "https://fixture.invalid/catalog" },
				hosts, client, NullLogger<PluginMarketplaceJsonToolExtensionSource>.Instance);
			ToolExtensionInfo extension = Assert.Single(await source.GetToolExtensionsAsync(CancellationToken.None));
			Assert.Equal("skillPackage", extension.Kind);
			Assert.Equal("1.2.3", extension.Version);
			Assert.Equal("https://packages.invalid/git/plugin.git", extension.PackageSourceUrl);
			Assert.Equal("v1.2.3", extension.PackageSourceRef);
			Assert.Contains("Installs only if the package has no hooks", extension.Description);
			Assert.Contains("plugin dependencies", extension.Description);
		}

		[Fact]
		public void PersistedRecordsKeepLegacyKeysAndSeparateSkillScopesAndProjects()
		{
			using Fixture fixture = new Fixture();
			JsonToolExtensionInstallStateStore store = new JsonToolExtensionInstallStateStore(new FileReference(Path.Combine(fixture.Root, "records.json")));
			ToolExtensionInfo user = fixture.Extension("codex");
			ToolExtensionInfo firstProject = user with { Parameters = new Dictionary<string, string> { ["scope"] = "project", ["projectRoot"] = Path.Combine(fixture.Root, "one") } };
			ToolExtensionInfo secondProject = firstProject with { Parameters = new Dictionary<string, string> { ["scope"] = "project", ["projectRoot"] = Path.Combine(fixture.Root, "two") } };
			ToolExtensionInfo legacy = user with { Kind = "editorExtension" };
			store.SetRecord(user, new ToolExtensionInstallRecord { Version = "user" });
			store.SetRecord(firstProject, new ToolExtensionInstallRecord { Version = "one" });
			store.SetRecord(secondProject, new ToolExtensionInstallRecord { Version = "two" });
			store.SetRecord(legacy, new ToolExtensionInstallRecord { Version = "legacy" });
			Assert.Equal("user", store.GetRecord(user)!.Version);
			Assert.Equal("one", store.GetRecord(firstProject)!.Version);
			Assert.Equal("one", store.GetRecord(firstProject with { Parameters = new Dictionary<string, string> { ["scope"] = "project", ["projectRoot"] = Path.Combine(fixture.Root, "one", ".") } })!.Version);
			Assert.Equal("two", store.GetRecord(secondProject)!.Version);
			Assert.Equal("legacy", store.GetRecord(legacy)!.Version);
			store.RemoveRecord(firstProject);
			Assert.Null(store.GetRecord(firstProject));
			Assert.Equal("two", store.GetRecord(secondProject)!.Version);
		}

		[Fact]
		public void ProjectRecordsFollowPlatformPathCaseRulesAcrossReloads()
		{
			using Fixture fixture = new Fixture();
			FileReference file = new FileReference(Path.Combine(fixture.Root, "project-records.json"));
			JsonToolExtensionInstallStateStore store = new JsonToolExtensionInstallStateStore(file);
			string firstRoot = Path.Combine(fixture.Root, "CaseProject");
			string secondRoot = Path.Combine(fixture.Root, "caseproject");
			ToolExtensionInfo first = fixture.Extension("codex") with
			{
				Parameters = new Dictionary<string, string> { ["scope"] = "project", ["projectRoot"] = firstRoot },
			};
			ToolExtensionInfo second = first with
			{
				Parameters = new Dictionary<string, string> { ["scope"] = "project", ["projectRoot"] = secondRoot },
			};
			store.SetRecord(first, new ToolExtensionInstallRecord { Version = "first", SkillDirectory = firstRoot });
			store.SetRecord(second, new ToolExtensionInstallRecord { Version = "second", SkillDirectory = secondRoot });

			AssertRecords(store);
			AssertRecords(new JsonToolExtensionInstallStateStore(file));

			void AssertRecords(JsonToolExtensionInstallStateStore records)
			{
				Assert.Equal(OperatingSystem.IsWindows() ? "second" : "first", records.GetRecord(first)!.Version);
				Assert.Equal("second", records.GetRecord(second)!.Version);
				Assert.Equal(OperatingSystem.IsWindows() ? 0 : 1, records.GetOtherSkillRecords(first).Count);
			}
		}

		static string ArgumentAfter(string[] arguments, string option) => arguments[Array.IndexOf(arguments, option) + 1];
		record Call(string FileName, string[] Arguments);

		sealed class Fixture : IDisposable
		{
			public string Root { get; } = Path.Combine(TestDirectories.GetTempPath(), $"GhSkills-{Guid.NewGuid():N}");
			public string UserDirectory => Path.Combine(Root, "user");
			public string SourceDirectory => Path.Combine(Root, "source");
			public SkillRunner Runner { get; } = new SkillRunner();
			public MemoryStore Store { get; } = new MemoryStore();
			public GhSkillToolExtensionOperations Operations { get; }

			public Fixture()
			{
				Directory.CreateDirectory(SourceDirectory);
				File.WriteAllText(Path.Combine(SourceDirectory, "source-marker.txt"), "package content");
				Runner.ExecutablePath = Path.Combine(Root, "bundled", "bin", "gh.exe");
				Operations = new GhSkillToolExtensionOperations(Root, Runner, Runner, Store, NullLogger.Instance, UserDirectory, readEnvironmentVariable: _ => null);
			}

			public ToolExtensionInfo Extension(string agent) => new ToolExtensionInfo
			{
				Host = agent, Kind = "skillPackage", Id = "test-package", Management = "install", Version = "1.0.0", ToolDir = new DirectoryReference(SourceDirectory),
			};

			public ConfiguredToolExtensionProvider Provider(string agent) => new ConfiguredToolExtensionProvider(Runner, Store,
				new[] { new ToolExtensionHostInfo { Host = agent, Adapter = new ToolExtensionHostAdapterDeploySettings { SkillAgent = agent, SupportedKinds = new List<string> { "skillPackage" } } } },
				NullLogger<ConfiguredToolExtensionProvider>.Instance, TimeSpan.FromSeconds(30), TimeSpan.FromSeconds(30), Operations);

			public string Destination(string agent)
			{
				Assert.True(Operations.TryGetDestination(Extension(agent), agent, out string directory, out string error), error);
				return directory;
			}

			public void WriteSource(string relative, string content)
			{
				string path = Path.Combine(SourceDirectory, relative);
				Directory.CreateDirectory(Path.GetDirectoryName(path)!);
				File.WriteAllText(path, content);
			}

			public string WriteInstalled(string agent, string relative, string content)
			{
				string path = Path.Combine(Destination(agent), relative);
				Directory.CreateDirectory(Path.GetDirectoryName(path)!);
				File.WriteAllText(path, content);
				return path;
			}

			public void Dispose()
			{
				Directory.Delete(Root, true);
			}
		}

		sealed class MemoryStore : IToolExtensionInstallStateStore
		{
			readonly Dictionary<string, ToolExtensionInstallRecord> _records = new Dictionary<string, ToolExtensionInstallRecord>();
			public ToolExtensionInstallRecord? GetRecord(ToolExtensionInfo extension) => _records.GetValueOrDefault(extension.Host + extension.Id);
			public void SetRecord(ToolExtensionInfo extension, ToolExtensionInstallRecord record) => _records[extension.Host + extension.Id] = record;
			public void RemoveRecord(ToolExtensionInfo extension) => _records.Remove(extension.Host + extension.Id);
			public IReadOnlyList<ToolExtensionInstallRecord> GetOtherSkillRecords(ToolExtensionInfo extension)
				=> _records.Where(pair => pair.Key != extension.Host + extension.Id).Select(pair => pair.Value).ToArray();
		}

		sealed class JsonHandler : HttpMessageHandler
		{
			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
				=> Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK)
				{
					Content = new StringContent("""{"plugins":[{"name":"plugin","version":"1.2.3","description":"Package","source":{"url":"https://packages.invalid/git/plugin.git","ref":"v1.2.3"}}]}"""),
				});
		}

		sealed class SkillRunner : IToolExtensionProcessRunner, IManagedGhCli
		{
			public string ExecutablePath { get; set; } = String.Empty;
			public List<Call> Calls { get; } = new List<Call>();
			public Dictionary<string, string> Files { get; } = new Dictionary<string, string> { ["alpha/SKILL.md"] = "alpha original" };
			public bool FailInventory { get; set; }
			public string? InventoryJson { get; set; }
			public Action? AfterPreparation { get; set; }
			public Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, CancellationToken cancellationToken) => throw new NotSupportedException();
			public Task<ToolExtensionProcessResult> OpenUrlAsync(string url, CancellationToken cancellationToken) => throw new NotSupportedException();
			public Task<ToolExtensionProcessResult> RunAsync(IReadOnlyList<string> arguments, string workingDirectory, CancellationToken cancellationToken)
				=> RunAsync(ExecutablePath, arguments, new ToolExtensionProcessOptions { WorkingDirectory = workingDirectory }, cancellationToken);

			public Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, ToolExtensionProcessOptions options, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				string[] args = arguments.ToArray();
				Calls.Add(new Call(fileName, args));
				string root = ArgumentAfter(args, "--dir");
				if (args[1] == "install")
				{
					foreach (KeyValuePair<string, string> file in Files)
					{
						string path = Path.Combine(root, file.Key);
						Directory.CreateDirectory(Path.GetDirectoryName(path)!);
						File.WriteAllText(path, file.Value);
					}
					AfterPreparation?.Invoke();
					return Task.FromResult(new ToolExtensionProcessResult(0, true, null));
				}
				if (FailInventory)
				{
					return Task.FromResult(new ToolExtensionProcessResult(23, true, null, StandardError: "fixture inventory failure"));
				}
				string json = InventoryJson ?? JsonSerializer.Serialize(Directory.GetDirectories(root).Where(path => File.Exists(Path.Combine(path, "SKILL.md")))
					.Select(path => new { skillName = Path.GetFileName(path), path, sourceURL = "fixture" }));
				return Task.FromResult(new ToolExtensionProcessResult(0, true, null, json));
			}
		}
	}
}
