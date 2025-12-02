// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using UnrealBuildTool.Storage;

namespace UnrealBuildTool.Actions.ResultStore;

internal class ContentAddressableActionResultStore(IStorageProvider storageProvider)
	: IActionResultStore
{
	/// <inheritdoc />
	public async Task<ActionResult?> LoadResultAsync(IExternalAction action, CancellationToken cancellationToken)
	{
		IoHash actionHash = GetActionHash(action);
		using Stream? stream = storageProvider.CreateReader(actionHash);
		if (stream is null)
		{
			return null;
		}

		return await JsonSerializer.DeserializeAsync<ActionResult>(stream, cancellationToken: cancellationToken);
	}

	/// <inheritdoc />
	public async Task StoreResultAsync(IExternalAction action, ActionResult result, CancellationToken cancellationToken)
	{
		IoHash actionHash = GetActionHash(action);
		using Stream stream = storageProvider.CreateWriter(actionHash, cancellationToken);
		await JsonSerializer.SerializeAsync(stream, result, cancellationToken: cancellationToken);
	}

	private IoHash GetActionHash(IExternalAction action)
	{
		using Blake3.Hasher hasher = Blake3.Hasher.New();
		hasher.Update(action.CommandPath.FullName.AsSpan());
		hasher.Update(action.CommandArguments.AsSpan());
		hasher.Update(action.CommandVersion.AsSpan());
		return IoHash.FromBlake3(hasher);
	}
}
