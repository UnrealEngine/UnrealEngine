// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	/// <param name="SignInRequired">Sources that returned no tools in the latest result because the user is not signed in.</param>
	public sealed record ToolCatalogRefreshState(bool IsRefreshing, ToolCatalogRefreshResult? Result = null, bool IsCancelled = false, IReadOnlyList<ToolSourceSignIn>? SignInRequired = null);

	/// <summary>
	/// A tool source that lists its tools only after the user signs in.
	/// </summary>
	/// <param name="Name">Source name shown in the sign-in prompt.</param>
	/// <param name="SignInAsync">Signs in interactively. The source requests a catalog refresh afterwards.</param>
	public sealed record ToolSourceSignIn(string Name, Func<CancellationToken, Task> SignInAsync);
}
