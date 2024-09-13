// Copyright Epic Games, Inc. All Rights Reserved.

namespace HordeTrayApp
{
	/// <summary>
	/// Interface for the tool catalog
	/// </summary>
	public interface IToolCatalog
	{
		/// <summary>
		/// List of available tools
		/// </summary>
		IReadOnlyList<IToolCatalogItem> Items { get; }

		/// <summary>
		/// Notification that some property of the items list has changed
		/// </summary>
		event Action? OnItemsChanged;
	}
}
