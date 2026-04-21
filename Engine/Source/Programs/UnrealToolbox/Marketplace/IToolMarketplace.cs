// Copyright Epic Games, Inc. All Rights Reserved.

#nullable enable

namespace UnrealToolbox
{
	/// <summary>
	/// Interface for a source of tools that can be discovered and installed via the tool catalog.
	/// </summary>
	interface IToolMarketplace
	{
		/// <summary>
		/// Event fired when the marketplace state changes (e.g. connection settings updated).
		/// The tool catalog will re-poll when this fires.
		/// </summary>
		event Action? OnStateChanged;

		/// <summary>
		/// Gets the list of tools available from this marketplace.
		/// The marketplace is responsible for its own platform filtering.
		/// </summary>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>List of tools available from this source</returns>
		Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken);
	}
}
