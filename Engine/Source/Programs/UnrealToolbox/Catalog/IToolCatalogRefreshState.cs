// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	/// <summary>
	/// Optional transient activity and outcomes for tool source refreshes, independent of inventory changes.
	/// </summary>
	public interface IToolCatalogRefreshState
	{
		/// <summary>
		/// Current activity and the most recent aggregate outcome.
		/// </summary>
		ToolCatalogRefreshState RefreshState { get; }

		/// <summary>
		/// Raised on the catalog's captured synchronization context when one is available.
		/// </summary>
		event Action? OnRefreshStateChanged;
	}

	/// <summary>
	/// An immutable refresh snapshot. Cancellation is distinct from an aggregate source result.
	/// </summary>
	/// <param name="IsRefreshing">Whether a shared source refresh is active.</param>
	/// <param name="Result">The latest result, retained during a later refresh and cleared by terminal cancellation.</param>
	/// <param name="IsCancelled">Whether the latest active refresh ended through non-superseded cancellation.</param>
	public sealed record ToolCatalogRefreshState(bool IsRefreshing, ToolCatalogRefreshResult? Result = null, bool IsCancelled = false);
}
