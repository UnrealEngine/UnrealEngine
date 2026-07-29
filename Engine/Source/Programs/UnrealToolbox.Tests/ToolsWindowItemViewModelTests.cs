// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the dependency-related derived properties added to
	/// <see cref="ToolsWindowItemViewModel"/> in the UGS dependency UI workstream:
	/// DependencyText / ShowDependencies, RequiredByText / ShowRequiredBy,
	/// CanRemove / RemoveTooltip, and the Remove() guard.
	/// Visible to this assembly via [InternalsVisibleTo("UnrealToolbox.Tests")] in
	/// UnrealToolbox/AssemblyInfo.cs.
	/// </summary>
	public class ToolsWindowItemViewModelTests
	{
		// Mutable fake: properties use `set` (not `init`) so tests can change state after the
		// VM has subscribed to OnItemChanged, then call RaiseChanged() to verify the VM
		// re-derives. Object initializer syntax still works at construction time.
		sealed class FakeCatalogItem : IToolCatalogItem
		{
			public ToolId Id { get; init; } = new ToolId("test-tool");
			public string Name { get; set; } = "TestTool";
			public string Description { get; set; } = "Test description";
			public ToolDeploymentInfo? Latest { get; set; }
			public bool IsInstallReady { get; set; } = true;
			public CurrentToolDeploymentInfo? Current { get; set; }
			public PendingToolDeploymentInfo? Pending { get; set; }
			public ToolSourceInfo? Source { get; set; }
			public IReadOnlyList<string> DependencyNames { get; set; } = Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; set; } = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions { get; set; } = Array.Empty<ToolExtensionInfo>();
			public bool IsPinned { get; set; }
			public int PinOrder { get; set; }

			public int InstallCalls { get; private set; }
			public int UninstallCalls { get; private set; }
			public int OpenDirectoryCalls { get; private set; }

			public event Action? OnItemChanged;
			public void Cancel() { }
			public void Install() => InstallCalls++;
			public void Uninstall() => UninstallCalls++;
			public void Run() { }
			public void OpenDirectory() => OpenDirectoryCalls++;

			/// <summary>Raises OnItemChanged. Tests should mutate state first, then call this.</summary>
			public void RaiseChanged() => OnItemChanged?.Invoke();
		}

		sealed class FakeCatalog : IToolCatalog
		{
			public IReadOnlyList<IToolCatalogItem> Items { get; } = Array.Empty<IToolCatalogItem>();
			public Task InitialRefreshCompletedTask { get; } = Task.CompletedTask;
			public bool AutoUpdate { get; set; } = true;
#pragma warning disable CS0067 // Event needed to satisfy IToolCatalog; tests don't fire it.
			public event Action? OnItemsChanged;
#pragma warning restore CS0067
			public void RequestUpdate() { }
			public void SetPinned(ToolId id, bool pinned) { }
		}

		static ToolsWindowItemViewModel CreateVm(FakeCatalogItem item)
			=> new ToolsWindowItemViewModel(item, new FakeCatalog());

		static CurrentToolDeploymentInfo MakeCurrent(ToolConfig config)
			=> new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
				"1.0",
				new DirectoryReference(Path.GetTempPath()),
				config);

		// ---------- Derived display properties (Theory tables) ----------

		// DependencyNames serialized as a comma-separated string in [InlineData] because
		// attribute arguments must be compile-time constants and array initializers aren't.
		// Empty string maps to an empty list. Names containing CamelCase boundaries are
		// expanded by SplitCamelCase ("MyDepName" -> "My Dep Name").
		[AvaloniaTheory]
		[InlineData("",                    "",                              false)]
		[InlineData("Dep1",                "Requires: Dep1",                true)]
		[InlineData("Alpha,Beta,Gamma",    "Requires: Alpha, Beta, Gamma",  true)]
		[InlineData("MyDepName",           "Requires: My Dep Name",         true)]
		[InlineData("AlreadySpaced Name",  "Requires: AlreadySpaced Name",  true)] // SplitCamelCase no-ops on names that already contain a space
		public void DependencyTextDerivedFromDependencyNames(string namesCsv, string expectedText, bool expectedShow)
		{
			string[] names = String.IsNullOrEmpty(namesCsv) ? Array.Empty<string>() : namesCsv.Split(',');
			ToolsWindowItemViewModel vm = CreateVm(new FakeCatalogItem
			{
				DependencyNames = names,
			});

			Assert.Equal(expectedText, vm.DependencyText);
			Assert.Equal(expectedShow, vm.ShowDependencies);
		}

		// RequiredBy state drives both the explanatory text AND the CanRemove guard, so the
		// table also pins the cross-property contract: empty -> CanRemove=true with generic
		// tooltip, populated -> CanRemove=false with descriptive tooltip.
		[AvaloniaTheory]
		[InlineData("",        "",                       false, true,  "Remove")]
		[InlineData("Other",   "Required by: Other",     true,  false, "Required by Other")]
		[InlineData("A,B",     "Required by: A, B",      true,  false, "Required by A, B")]
		[InlineData("MyTool",  "Required by: My Tool",   true,  false, "Required by My Tool")]
		public void RequiredByDrivesTextShowAndRemoveState(
			string requirersCsv,
			string expectedText,
			bool expectedShow,
			bool expectedCanRemove,
			string expectedTooltip)
		{
			string[] requirers = String.IsNullOrEmpty(requirersCsv) ? Array.Empty<string>() : requirersCsv.Split(',');
			ToolsWindowItemViewModel vm = CreateVm(new FakeCatalogItem
			{
				RequiredByNames = requirers,
			});

			Assert.Equal(expectedText, vm.RequiredByText);
			Assert.Equal(expectedShow, vm.ShowRequiredBy);
			Assert.Equal(expectedCanRemove, vm.CanRemove);
			Assert.Equal(expectedTooltip, vm.RemoveTooltip);
		}

		[AvaloniaFact]
		public void RemoveNoOpWhenRequiredBySomethingElse()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				RequiredByNames = new[] { "Blocker" },
			};
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.False(vm.CanRemove);

			vm.Remove();

			Assert.Equal(0, item.UninstallCalls);
		}

		[AvaloniaFact]
		public void RemoveCallsUninstallWhenAllowed()
		{
			FakeCatalogItem item = new FakeCatalogItem();
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.True(vm.CanRemove);

			vm.Remove();

			Assert.Equal(1, item.UninstallCalls);
		}

		[AvaloniaFact]
		public void CachedMarketplaceMetadataBlocksInstallUntilLiveRefresh()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				Latest = new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0"),
				IsInstallReady = false,
			};
			ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.True(vm.ShowAdd);
			Assert.False(vm.CanInstall);
			Assert.False(vm.IsStatusBadgeClickable);
			Assert.Equal("Connecting...", vm.StatusText);
			vm.Add();
			Assert.Equal(0, item.InstallCalls);

			item.IsInstallReady = true;
			item.RaiseChanged();

			Assert.True(vm.CanInstall);
			Assert.True(vm.IsStatusBadgeClickable);
			Assert.Equal("Install", vm.StatusText);
			vm.Add();
			Assert.Equal(1, item.InstallCalls);
		}

		[AvaloniaFact]
		public void InstalledToolWithoutRunCommandOffersOpenFolder()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent(new ToolConfig()),
			};
			ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.False(vm.ShowRun);
			Assert.True(vm.ShowOpenFolder);
			Assert.Contains("No launch command", vm.OpenFolderTooltip, StringComparison.Ordinal);

			vm.OpenFolder();

			Assert.Equal(1, item.OpenDirectoryCalls);
		}

		// ---------- OnItemChanged re-derivation tests ----------
		// The VM subscribes to _item.OnItemChanged in its ctor and calls UpdateFromModel on
		// every fire. A regression where it stops listening would silently freeze the UI
		// at the catalog state at construction time. These tests pin that contract.

		[AvaloniaFact]
		public void OnItemChangedAddingDependencyUpdatesDependencyText()
		{
			FakeCatalogItem item = new FakeCatalogItem();
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.False(vm.ShowDependencies);

			item.DependencyNames = new[] { "NewDep" };
			item.RaiseChanged();

			Assert.Equal("Requires: New Dep", vm.DependencyText);
			Assert.True(vm.ShowDependencies);
		}

		[AvaloniaFact]
		public void OnItemChangedGainingRequirerBlocksRemove()
		{
			FakeCatalogItem item = new FakeCatalogItem();
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.True(vm.CanRemove);

			item.RequiredByNames = new[] { "Consumer" };
			item.RaiseChanged();

			Assert.False(vm.CanRemove);
			Assert.Equal("Required by Consumer", vm.RemoveTooltip);
		}

		[AvaloniaFact]
		public void OnItemChangedLosingRequirerRestoresRemove()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				RequiredByNames = new[] { "Consumer" },
			};
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.False(vm.CanRemove);

			item.RequiredByNames = Array.Empty<string>();
			item.RaiseChanged();

			Assert.True(vm.CanRemove);
			Assert.Equal("Remove", vm.RemoveTooltip);
		}

		[AvaloniaFact]
		public void DisposeUnsubscribesFromOnItemChangedLaterChangesAreIgnored()
		{
			FakeCatalogItem item = new FakeCatalogItem();
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.False(vm.ShowDependencies);

			vm.Dispose();

			// Mutate after dispose. If the VM is still subscribed, this would update
			// DependencyText/ShowDependencies. The contract says it must not.
			item.DependencyNames = new[] { "PostDispose" };
			item.RaiseChanged();

			Assert.False(vm.ShowDependencies);
			Assert.Equal(String.Empty, vm.DependencyText);
		}
	}
}
