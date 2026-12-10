// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using System.Threading.Tasks;

namespace EpicGames.Perforce.Tests;

/// <summary>
/// In-memory output that knows nothing about tracking: it does not implement the sink interface, so it behaves like an output from before tracking existed.
/// </summary>
class TestPerforceOutput : IPerforceOutput
{
	public ReadOnlyMemory<byte> Data { get; private set; }

	public TestPerforceOutput(byte[] data)
	{
		Data = data;
	}

	bool _served;

	// All the data is there from the start, so it is "read" once. Reporting more data whenever any is left would make a reader
	// that cannot parse the remainder spin forever instead of failing.
	public Task<bool> ReadAsync(CancellationToken token)
	{
		bool hasData = !_served && Data.Length > 0;
		_served = true;
		return Task.FromResult(hasData);
	}

	public void Discard(int numBytes) => Data = Data.Slice(numBytes);
	public ValueTask DisposeAsync() => new();
}
