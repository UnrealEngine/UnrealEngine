// Copyright Epic Games, Inc. All Rights Reserved.

using System.Threading;
using System.Threading.Tasks;

namespace UnrealBuildTool.Actions.ResultStore;

internal class NullActionResultStore : IActionResultStore
{
	/// <inheritdoc />
	public Task<ActionResult?> LoadResultAsync(IExternalAction action, CancellationToken cancellationToken)
	{
		return Task.FromResult<ActionResult?>(null);
	}

	/// <inheritdoc />
	public Task StoreResultAsync(IExternalAction action, ActionResult result, CancellationToken cancellationToken)
	{
		return Task.CompletedTask;
	}
}
