// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using HordeServer.Agents.Pools;

namespace HordeServer.Agents.Fleet
{
	/// <summary>
	/// A pool the fleet service sized this tick. Scaling it may have been disabled, a no-op or failed: the size is what its strategy wanted regardless.
	/// </summary>
	/// <param name="Pool">The pool</param>
	/// <param name="Agents">Agents in the pool when it was sized</param>
	/// <param name="Strategy">Name of the strategy that sized it</param>
	/// <param name="Result">How that strategy sized it</param>
	public record ScaledPool(IPoolConfig Pool, List<IAgent> Agents, string Strategy, PoolSizeResult Result);

	/// <summary>
	/// Observes each fleet tick, after every pool has been scaled
	/// </summary>
	public interface IPoolSizeObserver
	{
		/// <summary>
		/// Called once per tick with every pool that was sized, whatever the outcome of scaling it; pools whose sizing threw are left out
		/// </summary>
		Task OnPoolsScaledAsync(IReadOnlyList<ScaledPool> pools, CancellationToken cancellationToken);
	}
}
