// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.Implementation;

/// <summary>
/// Collects resources from parallel request workers without accessing the HTTP response.
/// </summary>
internal sealed class RequestDisposalCollection : IAsyncDisposable
{
	private readonly Lock _lock = new Lock();
	private List<IAsyncDisposable>? _resources;
	private bool _completed;

	public ValueTask AddAsync(IAsyncDisposable resource)
	{
		lock (_lock)
		{
			if (!_completed)
			{
				_resources ??= new List<IAsyncDisposable>();
				_resources.Add(resource);
				return ValueTask.CompletedTask;
			}
		}

		// A read can finish after an error has ended the request. Do not leave its download unowned.
		return resource.DisposeAsync();
	}

	public async ValueTask DisposeAsync()
	{
		List<IAsyncDisposable>? resources;
		lock (_lock)
		{
			_completed = true;
			resources = _resources;
			_resources = null;
		}

		if (resources == null)
		{
			return;
		}

		List<Exception>? exceptions = null;
		// Preserve the reverse registration order used by response completion callbacks.
		for (int i = resources.Count - 1; i >= 0; i--)
		{
			try
			{
				await resources[i].DisposeAsync();
			}
			catch (Exception exception)
			{
				// One failing download must not prevent the others from being released.
				exceptions ??= new List<Exception>();
				exceptions.Add(exception);
			}
		}

		if (exceptions != null)
		{
			throw new AggregateException("Failed to dispose request resources.", exceptions);
		}
	}
}
