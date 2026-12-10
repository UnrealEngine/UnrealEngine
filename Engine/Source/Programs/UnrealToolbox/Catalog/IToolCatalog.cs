// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	/// <summary>
	/// Outcome of checking the configured tool sources, independent of tool installation.
	/// </summary>
	public enum ToolCatalogRefreshResult
	{
		/// <summary>All configured sources returned a complete result.</summary>
		Success,
		/// <summary>A source requires authentication.</summary>
		AuthenticationRequired,
		/// <summary>At least one source could not be fully refreshed.</summary>
		Failed,
		/// <summary>No tool sources are configured.</summary>
		Unavailable,
	}

	/// <summary>
	/// Interface for the tool catalog
	/// </summary>
	public interface IToolCatalog
	{
		/// <summary>
		/// Whether to auto-update tools to latest
		/// </summary>
		bool AutoUpdate { get; set; }
		
		/// <summary>
		/// Asynchronously request an update of tool catalog
		/// Listen on <see cref="OnItemsChanged"/> for when items actually update.
		/// </summary>
		void RequestUpdate();

		/// <summary>
		/// Requests a fresh source check and waits for its result. Cancelling the wait does not cancel shared polling.
		/// </summary>
		Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken);

		/// <summary>
		/// Requests a source check for an MCP client and waits for its result. That pass does not start automatic updates.
		/// </summary>
		Task<ToolCatalogRefreshResult> RequestUpdateFromMcpAsync(CancellationToken cancellationToken) => RequestUpdateAsync(cancellationToken);

		/// <summary>
		/// Current user-safe source recovery guidance, or null when none is available.
		/// </summary>
		string? RefreshError => null;

		/// <summary>
		/// Completes after the first marketplace refresh attempt.
		/// </summary>
		Task InitialRefreshCompletedTask { get; }

		/// <summary>
		/// List of available tools
		/// </summary>
		IReadOnlyList<IToolCatalogItem> Items { get; }

		/// <summary>
		/// Set whether a tool is pinned
		/// </summary>
		void SetPinned(ToolId id, bool pinned);

		/// <summary>Commits a tool's automatic update preference. Null follows the global setting.</summary>
		Task SetAutoUpdateOverrideAsync(ToolId id, bool? value, CancellationToken cancellationToken = default)
			=> Task.FromException(new NotSupportedException("This catalog does not support per-tool update preferences."));

		/// <summary>
		/// Notification that some property of the items list has changed
		/// </summary>
		event Action? OnItemsChanged;
	}
}
