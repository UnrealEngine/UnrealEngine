// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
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

		/// <summary>
		/// Notification that some property of the items list has changed
		/// </summary>
		event Action? OnItemsChanged;
	}
}
