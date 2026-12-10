// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		static ToolOwnedToolDescriptor CreateOwnerCommandDescriptor(string id)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create(id);
			descriptor.ExternalInstallation!.SetupUrl = null;
			descriptor.InstallCommand = new ToolCommand { FileName = "owner-setup.exe" };
			descriptor.UninstallCommand = new ToolCommand { FileName = "owner-remove.exe" };
			return descriptor;
		}

		// MCP no longer reaches owner removal, so the catalog's own confirmation checks are what protect Toolbox UI requests.
		[Theory]
		[InlineData("revision")]
		[InlineData("snapshot")]
		[InlineData("unconfirmed")]
		public async Task OwnerRemovalWithAStaleOrMissingConfirmationStartsNothing(string mismatch)
		{
			using ToolOwnedWindowsEnvironment environment = new ToolOwnedWindowsEnvironment();
			ToolOwnedToolDescriptor descriptor = CreateOwnerCommandDescriptor("owner-stale-removal");
			OwnerOperationRunner runner = new OwnerOperationRunner();
			runner.Handle.Exit.SetResult(0);
			await using ToolCatalog catalog = CreateExternalCatalog(attributes: _ => FileAttributes.Normal, runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			ToolOwnedToolInfo owner = Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned);
			Assert.Equal(ExternalToolPresence.Present, owner.Observation.Presence);

			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Remove, mismatch == "revision" ? "stale" : owner.Revision,
				confirmedRemoval: mismatch != "unconfirmed", expectedSnapshotKey: mismatch == "snapshot" ? "stale" : owner.SnapshotKey));
			catalog.UpdateMainThread();

			Assert.Equal(0, runner.AwaitableStarts);
			Assert.Null(item.ToolOwned?.Operation);

			// The current confirmation still starts the owner's removal.
			await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Remove, owner.Revision, confirmedRemoval: true, expectedSnapshotKey: owner.SnapshotKey);
			Assert.Equal(1, runner.AwaitableStarts);
		}

		// An owner install command can run an installer as administrator, so through MCP only a setup page opens. Toolbox UI setup is unchanged.
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task McpOwnerSetupOpensOnlyASetupPage(bool setupPage)
		{
			using ToolOwnedWindowsEnvironment environment = new ToolOwnedWindowsEnvironment();
			ToolOwnedToolDescriptor descriptor = setupPage ? ToolOwnedDescriptorFixture.Create("owner-mcp-setup") : CreateOwnerCommandDescriptor("owner-mcp-setup");
			OwnerOperationRunner runner = new OwnerOperationRunner();
			runner.Handle.Exit.SetResult(0);
			await using ToolCatalog catalog = CreateExternalCatalog(attributes: _ => throw new FileNotFoundException(), runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			ToolOwnedToolInfo owner = Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned);
			Assert.Equal(setupPage, owner.OpensSetupPage);

			// A setup page opens without confirming installation, so the request reports no completion.
			Assert.False(await item.RequestOwnerSetupFromMcpAsync(owner.Revision, null, owner.SnapshotKey));
			catalog.UpdateMainThread();

			Assert.Equal(0, runner.AwaitableStarts);
			Assert.Equal(setupPage ? 1 : 0, runner.Detached.Count);
			if (setupPage)
			{
				Assert.Equal(ExternalToolOperationStatus.HandoffOpened, item.ToolOwned?.Operation?.Status);
				return;
			}
			Assert.Null(item.ToolOwned?.Operation);
			item.InstallFromMcp();
			catalog.UpdateMainThread();
			Assert.Null(item.ToolOwned?.Operation);
			Assert.Equal(0, runner.AwaitableStarts);

			await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, owner.Revision);
			Assert.Equal(1, runner.AwaitableStarts);
		}
	}
}
