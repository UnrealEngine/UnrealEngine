// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	/// <summary>
	/// Optional marketplace capability for refreshing operator messages independently of tool deployments.
	/// </summary>
	interface IToolNoticeSource : IToolMarketplace, IToolMarketplaceSource
	{
		/// <summary>
		/// Returns the current notices, or null when authentication prevents an authoritative refresh.
		/// An empty result clears previous notices. Failures must not be returned as an empty result.
		/// </summary>
		Task<IReadOnlyDictionary<ToolId, ToolNotice>?> GetNoticesAsync(CancellationToken cancellationToken);
	}
}
