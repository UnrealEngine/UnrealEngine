// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		static ToolRemovalSnapshot? CreateRemovalSnapshot(ToolId id, ItemState state)
			=> state.Current is not { } current || state.ToolOwnedIntegration != null || state.InvalidToolOwnedState != null
				? null
				: new ToolRemovalSnapshot(id, current.Id, current.Version, current.Dir?.FullName, state.ManagedToolsRoot,
					state.MarketplaceSource, state.IsManifestMsi, state.MsiProductId, state.CurrentMsiProductCode,
					state.CurrentMsiUpgradeCode, (int?)state.CurrentMsiInstallContext, state.CurrentMsiUserSid,
					state.CurrentMsiPackageSha256, current.Config.UninstallCommand == null ? null : ToolLaunchProfileSelection.GetCommandKey(current.Config.UninstallCommand),
					current.Config.RequiresElevation);

		void ValidateRemovalSnapshot(Item item, ToolRemovalSnapshot? expected)
		{
			if (expected == null)
			{
				return;
			}
			lock (_workerThreadLockObject)
			{
				if (!_items.TryGetValue(item.Id, out Item? live) || !ReferenceEquals(item, live)
					|| item._state.LifecycleTransitionBlocked || CreateRemovalSnapshot(item.Id, item._state) != expected)
				{
					throw new InvalidOperationException("The installation changed after confirmation. Review its current status before uninstalling.");
				}
			}
		}
	}
}
