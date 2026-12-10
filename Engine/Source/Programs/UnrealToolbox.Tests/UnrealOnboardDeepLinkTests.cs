// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the deep-link grammar <see cref="UnrealOnboardPlugin"/> claims — the scheme it declares for OS
	/// registration and host routing, <see cref="UnrealOnboardDeepLink.TryParse"/>'s decision for an incoming url
	/// (which verb + resource + source + locator-kind combinations are actions this plugin takes, with which locator,
	/// and which urls are left for the next plugin), and the dispatch <see cref="UnrealOnboardPlugin.HandleUrl"/>
	/// performs.
	/// </summary>
	public class UnrealOnboardDeepLinkTests
	{
		const string DepotPath = "//depot/usr/onboard/Onboards/project-main.json";

		[Fact]
		public void DeclaredScheme_isTheTopLevelUnrealOnboardScheme()
		{
			// D-A-29: one top-level scheme per plugin. The scheme is what the host writes to the registry and matches
			// an incoming url against, so it is part of the plugin's contract, not an internal detail.
			Assert.Equal("unreal-onboard", UnrealOnboardPlugin.UrlScheme);
		}

		[Fact]
		public void Plugin_claims_the_scheme_for_host_routing()
		{
			Assert.Equal(new[] { UnrealOnboardPlugin.UrlScheme }, MakePlugin().UrlProtocols);
		}

		// --- launch/travel-package/catalog/byId ---------------------------------------------------------------------

		[Fact]
		public void Catalog_launch_link_carries_the_identifier()
		{
			LaunchCatalogPackageLink link = Assert.IsType<LaunchCatalogPackageLink>(
				UnrealOnboardDeepLink.TryParse(new Uri("unreal-onboard://launch/travel-package/catalog/byId/project-main-onboard")));

			Assert.Equal("project-main-onboard", link.Identifier);
		}

		[Fact]
		public void IdentifierCasingAndTildeSurviveTheRoundTrip()
		{
			// The locator lives in the path precisely so it arrives verbatim: an authority would be lowercased, and
			// '~' — which a slugified identifier can contain — is not parsable as one.
			LaunchCatalogPackageLink link = Assert.IsType<LaunchCatalogPackageLink>(
				UnrealOnboardDeepLink.TryParse(new Uri("unreal-onboard://launch/travel-package/catalog/byId/Project_Main~1.0")));

			Assert.Equal("Project_Main~1.0", link.Identifier);
		}

		[Fact]
		public void PercentEncodedIdentifier_isDecoded()
		{
			LaunchCatalogPackageLink link = Assert.IsType<LaunchCatalogPackageLink>(
				UnrealOnboardDeepLink.TryParse(new Uri("unreal-onboard://launch/travel-package/catalog/byId/my%20pass")));

			Assert.Equal("my pass", link.Identifier);
		}

		[Fact]
		public void GrammarWordCasing_isIgnored_andTheLocatorIsNotLowercased()
		{
			LaunchCatalogPackageLink link = Assert.IsType<LaunchCatalogPackageLink>(
				UnrealOnboardDeepLink.TryParse(new Uri("UNREAL-ONBOARD://LAUNCH/Travel-Package/CATALOG/ById/Project_Main")));

			Assert.Equal("Project_Main", link.Identifier);
		}

		// --- launch/travel-package/p4/byDepotPath -------------------------------------------------------------------

		[Fact]
		public void P4_launch_link_carries_the_escaped_depot_path()
		{
			// The canonical form escapes the locator, so the depot path's own '/' arrive as %2F and must survive the
			// split into grammar words.
			LaunchP4PackageLink link = Assert.IsType<LaunchP4PackageLink>(
				UnrealOnboardDeepLink.TryParse(new Uri($"unreal-onboard://launch/travel-package/p4/byDepotPath/{Uri.EscapeDataString(DepotPath)}")));

			Assert.Equal(DepotPath, link.DepotPath);
		}

		[Fact]
		public void P4_launch_link_carries_a_depot_path_written_with_literal_slashes()
		{
			// The locator is the whole remainder of the path, so an unescaped depot path (what a hand-written link
			// carries) arrives intact rather than truncated at its first '/'.
			LaunchP4PackageLink link = Assert.IsType<LaunchP4PackageLink>(
				UnrealOnboardDeepLink.TryParse(new Uri($"unreal-onboard://launch/travel-package/p4/byDepotPath/{DepotPath}")));

			Assert.Equal(DepotPath, link.DepotPath);
		}

		// --- add/catalog-source/p4/byDepotPath ---------------------------------------------------------------------

		[Fact]
		public void P4_catalog_source_add_link_carries_the_manifest_depot_path()
		{
			const string manifest = "//depot/usr/onboard/catalog/manifest.json";

			AddP4CatalogSourceLink link = Assert.IsType<AddP4CatalogSourceLink>(
				UnrealOnboardDeepLink.TryParse(new Uri($"unreal-onboard://add/catalog-source/p4/byDepotPath/{Uri.EscapeDataString(manifest)}")));

			Assert.Equal(manifest, link.DepotPath);
		}

		// --- urls this plugin does not claim -----------------------------------------------------------------------

		[Theory]
		[InlineData("horde-artifact://launch/travel-package/catalog/byId/id1")]        // another plugin's scheme
		[InlineData("unreal-onboard://open/travel-package/catalog/byId/id1")]          // unknown verb
		[InlineData("unreal-onboard://launch/journey/catalog/byId/id1")]               // unknown resource
		[InlineData("unreal-onboard://launch/travel-package/git/byId/id1")]            // unknown source
		[InlineData("unreal-onboard://launch/travel-package/catalog/byName/id1")]      // unknown locator kind
		[InlineData("unreal-onboard://launch/travel-package/catalog/byDepotPath/x")]   // combination the catalog has no lookup for
		[InlineData("unreal-onboard://launch/travel-package/p4/byId/id1")]             // combination the direct p4 path has no lookup for
		[InlineData("unreal-onboard://add/catalog-source/catalog/byId/id1")]           // combination that adds nothing
		[InlineData("unreal-onboard://add/travel-package/p4/byDepotPath/x")]           // verb/resource pair with no action
		[InlineData("unreal-onboard://launch/travel-package/catalog/byId/")]           // no locator
		[InlineData("unreal-onboard://launch/travel-package/catalog/byId")]            // no locator
		[InlineData("unreal-onboard://launch/travel-package/catalog/byId/%20")]        // whitespace-only locator
		[InlineData("unreal-onboard://launch/travel-package/catalog")]                 // truncated grammar
		[InlineData("unreal-onboard://launch/project-main-onboard")]                  // a locator where the resource belongs
		[InlineData("unreal-onboard://launch")]                                        // verb only
		public void UnclaimedUrl_isNotALink(string url)
		{
			Assert.Null(UnrealOnboardDeepLink.TryParse(new Uri(url)));
		}

		[Theory]
		[InlineData("horde-artifact://launch/travel-package/catalog/byId/id1")]
		[InlineData("unreal-onboard://open/travel-package/catalog/byId/id1")]
		[InlineData("unreal-onboard://launch/travel-package/git/byId/id1")]
		[InlineData("unreal-onboard://launch/travel-package/catalog/byId/")]
		[InlineData("unreal-onboard://launch/project-main-onboard")]
		public void HandleUrl_leaves_an_unclaimed_url_for_the_next_plugin(string url)
		{
			// First-match routing: false means "not mine", and nothing downstream is touched (the plugin under test is
			// built without collaborators, so any dispatch would fault).
			Assert.False(MakePlugin().HandleUrl(new Uri(url)));
		}

		// --- dispatch ----------------------------------------------------------------------------------------------

		[Fact]
		public async Task HandleUrl_adds_a_p4_catalog_source_link_and_reloads_the_catalog()
		{
			const string manifest = "//depot/usr/onboard/catalog/manifest.json";
			await using PluginHarness harness = new PluginHarness();

			Assert.True(harness.Plugin.HandleUrl(new Uri($"unreal-onboard://add/catalog-source/p4/byDepotPath/{Uri.EscapeDataString(manifest)}")));

			// The depot path is persisted as a configured source and the catalog is reloaded, so the newly-added
			// manifest's packages appear without a manual refresh.
			Assert.Equal(new[] { manifest }, harness.P4Source.ConfiguredPaths);
			await harness.Reloaded.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Equal(1, harness.CatalogReloads);
		}

		[Fact]
		public async Task HandleUrl_claims_an_already_configured_p4_catalog_source_without_reloading()
		{
			const string manifest = "//depot/usr/onboard/catalog/manifest.json";
			await using PluginHarness harness = new PluginHarness();
			Uri url = new Uri($"unreal-onboard://add/catalog-source/p4/byDepotPath/{Uri.EscapeDataString(manifest)}");

			Assert.True(harness.Plugin.HandleUrl(url));
			Assert.True(harness.Plugin.HandleUrl(url));

			// The link is still handled (the source is configured, which is what it asked for), but the duplicate adds
			// nothing and triggers no second reload.
			Assert.Equal(new[] { manifest }, harness.P4Source.ConfiguredPaths);
			await harness.Reloaded.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Equal(1, harness.CatalogReloads);
		}

		// --- Harness -----------------------------------------------------------------------------------------------

		// A plugin with no collaborators — enough to answer for the scheme it claims and to reject a url it does not
		// (neither path touches a collaborator).
		static UnrealOnboardPlugin MakePlugin()
			=> new UnrealOnboardPlugin(null!, null!, null!, new NoopLogger<UnrealOnboardPlugin>());

		// The plugin wired to a real Perforce source (persisting to a throwaway settings file) and a real coordinator,
		// so a dispatch that mutates configured state is observed end to end.
		sealed class PluginHarness : IAsyncDisposable
		{
			readonly FileReference _settingsFile;
			readonly TempAppDirectories _dirs;
			readonly UnrealOnboardCoordinator _coordinator;
			readonly CountingSource _refreshes = new CountingSource();

			public P4BoardingPassSource P4Source { get; }
			public UnrealOnboardPlugin Plugin { get; }

			public int CatalogReloads => _refreshes.Refreshes;
			public TaskCompletionSource Reloaded { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public PluginHarness()
			{
				_settingsFile = new FileReference(Path.Combine(Path.GetTempPath(), $"uc-deeplink-{Guid.NewGuid():N}.json"));
				JsonConfig<UnrealOnboardSettings> settings = new JsonConfig<UnrealOnboardSettings>(_settingsFile);
				P4Source = new P4BoardingPassSource(
					settings,
					new ManifestLoader(new NoopLogger<ManifestLoader>()),
					new IPackageParser[] { new BoardingPassParser() },
					new NoopLogger<P4BoardingPassSource>());

				_dirs = new TempAppDirectories();
				_coordinator = new UnrealOnboardCoordinator(
					new ITravelPackageSource[] { P4Source, _refreshes },
					new IPackageParser[] { new BoardingPassParser() },
					journey => new JourneyExecution(journey, _dirs, new NoopLogger<JourneyExecution>()),
					_dirs,
					new JourneyHistoryStore(_dirs, new NoopLogger<JourneyHistoryStore>()),
					settings,
					new FakeToolService(),
					new NoopLogger<UnrealOnboardCoordinator>());
				_coordinator.CatalogChanged += () =>
				{
					Reloaded.TrySetResult();
				};

				Plugin = new UnrealOnboardPlugin(_coordinator, null!, P4Source, new NoopLogger<UnrealOnboardPlugin>());
			}

			public async ValueTask DisposeAsync()
			{
				try
				{
					await _coordinator.StopAsync().WaitAsync(TimeSpan.FromSeconds(5));
				}
				finally
				{
					_dirs.Dispose();
					try
					{
						File.Delete(_settingsFile.FullName);
					}
					catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
					{
					}
				}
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

		sealed class CountingSource : ITravelPackageSource
		{
			public int Refreshes { get; private set; }
			public void Refresh() => Refreshes++;
			public async IAsyncEnumerable<CatalogEntry> ListAsync([System.Runtime.CompilerServices.EnumeratorCancellation] CancellationToken ct)
			{
				await Task.CompletedTask;
				yield break;
			}
			public Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct) => Task.FromResult<HydratedCard?>(null);
			public Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct) => Task.FromResult<byte[]?>(null);
			public Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct) => throw new PackageNotFoundException(identifier);
		}

		// Points the plugin's data directory at a throwaway temp folder, cleaned up on dispose.
		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-deeplink-{Guid.NewGuid():N}"));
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
