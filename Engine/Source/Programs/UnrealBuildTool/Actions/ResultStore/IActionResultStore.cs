// Copyright Epic Games, Inc. All Rights Reserved.

using System.Threading;
using System.Threading.Tasks;

namespace UnrealBuildTool.Actions.ResultStore;

/// <summary>
/// Persists the result of executing actions.
/// </summary>
internal interface IActionResultStore
{
	/// <summary>
	/// Load the result of executing a given action.
	/// </summary>
	/// <param name="action">The action to check results of.</param>
	/// <param name="cancellationToken">A token to allow cancelling the operation.</param>
	/// <returns>The result of the action, if it was previously persisted.</returns>
	Task<ActionResult?> LoadResultAsync(IExternalAction action, CancellationToken cancellationToken = default);

	/// <summary>
	/// Store the result of executing a given action.
	/// </summary>
	/// <param name="action">The action to store results of.</param>
	/// <param name="result">The result of the action to store.</param>
	/// <param name="cancellationToken">A token to allow cancelling the operation.</param>
	/// <returns></returns>
	Task StoreResultAsync(IExternalAction action, ActionResult result, CancellationToken cancellationToken = default);
}
