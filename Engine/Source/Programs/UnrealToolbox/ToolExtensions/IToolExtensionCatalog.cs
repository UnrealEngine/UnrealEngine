// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	/// <summary>
	/// Catalog of remote Tool Extensions.
	/// </summary>
	interface IToolExtensionCatalog
	{
		/// <summary>
		/// Current remote Tool Extension rows.
		/// </summary>
		IReadOnlyList<ToolExtensionInfo> Items { get; }

		/// <summary>
		/// Completes after the first refresh attempt.
		/// </summary>
		Task InitialRefreshCompletedTask { get; }

		/// <summary>
		/// Notification that remote Tool Extension rows changed.
		/// </summary>
		event Action? OnItemsChanged;

		/// <summary>
		/// Starts the catalog.
		/// </summary>
		void Start();

		/// <summary>
		/// Requests a refresh.
		/// </summary>
		void RequestUpdate();
	}
}
