// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the reverse-dependency mapping computed inside <see cref="ToolCatalog.UpdateMainThread"/>:
	/// for every installed item that declares <c>DependencyIds</c>, that item's display Name should
	/// appear in each dependency's <c>RequiredByNames</c>. The mapping is the data source for the
	/// "Required by:" UI line and the disabled-Remove guard, so a regression silently lets users
	/// uninstall tools that other tools require.
	///
	/// Drives the catalog directly via the (newly internal) <see cref="ToolCatalog.SetMarketplaceTools"/>
	/// rather than spinning up the background poll loop. The catalog ctor captures the current
	/// <see cref="SynchronizationContext"/>; xUnit's sync tests run with no SyncContext, so
	/// <c>PostMainThreadUpdate</c> falls through to a synchronous <c>UpdateMainThread</c> call.
	/// We force-clear the SyncContext at the top of each test as belt-and-braces in case the
	/// runner's host context (Visual Studio's TestExplorer, dotnet test, etc.) sets one.
	/// </summary>
	public class ToolCatalogTests : IDisposable
	{
		readonly SynchronizationContext? _previousSyncContext;

		public ToolCatalogTests()
		{
			_previousSyncContext = SynchronizationContext.Current;
			SynchronizationContext.SetSynchronizationContext(null);
		}

		public void Dispose()
		{
			SynchronizationContext.SetSynchronizationContext(_previousSyncContext);
		}

		static ToolCatalog CreateCatalog()
			=> new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance);

		static CurrentToolDeploymentInfo MakeCurrent(string version = "1.0")
		{
			return new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
				version,
				new DirectoryReference(Path.Combine(Path.GetTempPath(), "ToolCatalogTests")),
				new ToolConfig());
		}

		/// <summary>
		/// Drives <see cref="ToolCatalog.SetMarketplaceTools"/> and then explicitly flushes
		/// <see cref="ToolCatalog.UpdateMainThread"/>. The production path normally runs the
		/// flush via <c>PostMainThreadUpdate</c>, which dispatches through the captured
		/// <see cref="SynchronizationContext"/>. Under xUnit, that context async-posts, so
		/// tests that read <c>Items</c> immediately after see stale state. Calling
		/// <c>UpdateMainThread</c> directly makes the main-thread snapshot synchronous and
		/// removes the test from any threading nondeterminism.
		/// </summary>
		static void ApplyAndFlush(ToolCatalog catalog, params MarketplaceTool[] tools)
		{
			catalog.SetMarketplaceTools(tools);
			catalog.UpdateMainThread();
		}

		static MarketplaceTool MakeTool(
			ToolId id,
			string name,
			CurrentToolDeploymentInfo? current = null,
			IReadOnlyList<ToolId>? deps = null)
		{
			return new MarketplaceTool(
				id,
				name,
				$"{name} desc",
				MsiProductId: null,
				LatestDeployment: null,
				Source: null,
				CurrentDeployment: current,
				DependencyIds: deps);
		}

		[Fact]
		public void SetMarketplaceToolsNoDependenciesAllItemsHaveEmptyRequiredBy()
		{
			// ToolCatalog implements IAsyncDisposable only; tests don't call Start() so no
			// background tasks run, and leaving the catalog for GC is fine for sync tests.
			ToolCatalog catalog = CreateCatalog();
			ToolId aId = new ToolId("a");
			ToolId bId = new ToolId("b");

			ApplyAndFlush(catalog,
				MakeTool(aId, "Alpha"),
				MakeTool(bId, "Bravo"));

			IReadOnlyList<IToolCatalogItem> items = ((IToolCatalog)catalog).Items;
			Assert.True(items.Count >= 2, $"Expected >=2 items but found {items.Count}: [{String.Join(", ", items.Select(i => i.Id.ToString()))}]");
			IToolCatalogItem alpha = items.Single(i => i.Id == aId);
			IToolCatalogItem bravo = items.Single(i => i.Id == bId);
			Assert.Empty(alpha.RequiredByNames);
			Assert.Empty(bravo.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsInstalledConsumerPopulatesRequiredByOnProvider()
		{
			// ToolCatalog implements IAsyncDisposable only; tests don't call Start() so no
			// background tasks run, and leaving the catalog for GC is fine for sync tests.
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId providerId = new ToolId("provider");

			// Consumer must be Installed (Current != null) AND declare DependencyIds for the
			// reverse-dep mapping to fire. Both conditions are checked together in production.
			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));

			IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(i => i.Id == providerId);
			Assert.Equal(new[] { "Consumer" }, provider.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsUninstalledConsumerDoesNotPopulateRequiredBy()
		{
			// Consumer has DependencyIds but is NOT installed (Current == null). It should
			// not contribute to Provider's RequiredByNames -- otherwise users would see
			// "Required by X" for tools that X cannot actually use yet.
			// ToolCatalog implements IAsyncDisposable only; tests don't call Start() so no
			// background tasks run, and leaving the catalog for GC is fine for sync tests.
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId providerId = new ToolId("provider");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: null, deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));

			IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(i => i.Id == providerId);
			Assert.Empty(provider.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsMultipleConsumersAllRecordedOnProvider()
		{
			// ToolCatalog implements IAsyncDisposable only; tests don't call Start() so no
			// background tasks run, and leaving the catalog for GC is fine for sync tests.
			ToolCatalog catalog = CreateCatalog();
			ToolId c1 = new ToolId("consumer-one");
			ToolId c2 = new ToolId("consumer-two");
			ToolId providerId = new ToolId("provider");

			ApplyAndFlush(catalog,
				MakeTool(c1, "ConsumerOne", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(c2, "ConsumerTwo", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));

			IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(i => i.Id == providerId);
			Assert.Contains("ConsumerOne", provider.RequiredByNames);
			Assert.Contains("ConsumerTwo", provider.RequiredByNames);
			Assert.Equal(2, provider.RequiredByNames.Count);
		}

		[Fact]
		public void SetMarketplaceToolsConsumerWithMultipleDepsPopulatesAllProviders()
		{
			// ToolCatalog implements IAsyncDisposable only; tests don't call Start() so no
			// background tasks run, and leaving the catalog for GC is fine for sync tests.
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId p1 = new ToolId("provider-one");
			ToolId p2 = new ToolId("provider-two");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { p1, p2 }),
				MakeTool(p1, "ProviderOne"),
				MakeTool(p2, "ProviderTwo"));

			IToolCatalogItem p1Item = ((IToolCatalog)catalog).Items.Single(i => i.Id == p1);
			IToolCatalogItem p2Item = ((IToolCatalog)catalog).Items.Single(i => i.Id == p2);
			Assert.Equal(new[] { "Consumer" }, p1Item.RequiredByNames);
			Assert.Equal(new[] { "Consumer" }, p2Item.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsTransitivelyInstalledChainOnlyDirectRequirersListed()
		{
			// A -> B -> C, all installed. The reverse-dep mapping is direct only:
			//   B.RequiredByNames == [A], C.RequiredByNames == [B]
			// C's RequiredByNames does NOT transitively include A. This matches the production
			// algorithm (one pass, no transitive closure) and matches the user-facing semantics
			// of "what would I break by uninstalling this?"
			// ToolCatalog implements IAsyncDisposable only; tests don't call Start() so no
			// background tasks run, and leaving the catalog for GC is fine for sync tests.
			ToolCatalog catalog = CreateCatalog();
			ToolId aId = new ToolId("a");
			ToolId bId = new ToolId("b");
			ToolId cId = new ToolId("c");

			ApplyAndFlush(catalog,
				MakeTool(aId, "Atop",   current: MakeCurrent(), deps: new[] { bId }),
				MakeTool(bId, "Bridge", current: MakeCurrent(), deps: new[] { cId }),
				MakeTool(cId, "Cellar", current: MakeCurrent()));

			Assert.Empty(((IToolCatalog)catalog).Items.Single(i => i.Id == aId).RequiredByNames);
			Assert.Equal(new[] { "Atop" }, ((IToolCatalog)catalog).Items.Single(i => i.Id == bId).RequiredByNames);
			Assert.Equal(new[] { "Bridge" }, ((IToolCatalog)catalog).Items.Single(i => i.Id == cId).RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsReplacingToolsRecomputesRequiredByFromScratch()
		{
			// First call: Consumer requires Provider -> Provider.RequiredByNames = [Consumer].
			// Second call: same tools but Consumer no longer requires Provider.
			// Provider.RequiredByNames must clear; otherwise stale state would lock Remove.
			// ToolCatalog implements IAsyncDisposable only; tests don't call Start() so no
			// background tasks run, and leaving the catalog for GC is fine for sync tests.
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId providerId = new ToolId("provider");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));
			Assert.Equal(new[] { "Consumer" },
				((IToolCatalog)catalog).Items.Single(i => i.Id == providerId).RequiredByNames);

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: null),
				MakeTool(providerId, "Provider"));
			Assert.Empty(((IToolCatalog)catalog).Items.Single(i => i.Id == providerId).RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsDependencyOnUnknownToolIsTolerated()
		{
			// Consumer declares a dep on an Id that the catalog never sees. The reverse-dep
			// pass should not crash; it just won't have anything to attach the requirer to.
			// ToolCatalog implements IAsyncDisposable only; tests don't call Start() so no
			// background tasks run, and leaving the catalog for GC is fine for sync tests.
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId unknownId = new ToolId("never-registered");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { unknownId }));

			IToolCatalogItem consumer = ((IToolCatalog)catalog).Items.Single(i => i.Id == consumerId);
			Assert.Empty(consumer.RequiredByNames);
			Assert.DoesNotContain(((IToolCatalog)catalog).Items, i => i.Id == unknownId);
		}
	}
}
