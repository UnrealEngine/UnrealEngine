// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;

namespace Gauntlet;

/// <summary>
/// Supplies the jitter applied to retry backoff, from a seed logged on first use and replayable via
/// <c>-RpcRetryJitterSeed=</c>. Each call derives its own generator from
/// <c>(seed, RPC name, target name)</c>, so concurrency cannot perturb the schedule.
/// Note two simultaneous calls to the same RPC on the same target therefore draw identical jitter.
/// </summary>
public static class RpcRetryJitter
{
	/// <summary>
	/// Sentinel for "no seed supplied on the command line". Chosen so that every ordinary value -
	/// including <c>0</c> - remains usable as a real seed; comparing against 0 would make a run
	/// that reported seed 0 impossible to replay.
	/// </summary>
	private const int NoSeedSupplied = int.MinValue;

	private static readonly object SeedLock = new object();

	private static int? ActiveSeed;
	private static bool bSeedLogged;

	/// <summary>
	/// The seed in use for this process. Resolved on first use from <c>-RpcRetryJitterSeed=</c> if
	/// supplied, otherwise generated. Reading this forces resolution.
	/// </summary>
	public static int Seed
	{
		get
		{
			EnsureInitialized();

			// EnsureInitialized guarantees this is set.
			return ActiveSeed!.Value;
		}
	}

	/// <summary>
	/// Overrides the seed for reproducing a previous run. Call before any retry occurs; calling it
	/// later re-seeds mid-run and the timings will not match end to end.
	/// </summary>
	public static void SetSeed(int InSeed)
	{
		lock (SeedLock)
		{
			ActiveSeed = InSeed;

			// Mark as logged: the line below IS the report for this seed. Leaving this false would
			// make the next EnsureInitialized log the same seed a second time.
			bSeedLogged = true;
		}

		Log.Info($"RPC retry jitter seed set explicitly to {InSeed}. "
			+ $"Reproduce this run's backoff timings with -RpcRetryJitterSeed={InSeed}");
	}

	/// <summary>
	/// Creates a generator for one RPC call. Identical inputs always produce an identical sequence,
	/// regardless of what other calls are doing concurrently.
	/// </summary>
	/// <param name="InRpcName">Name of the RPC, part of the call's identity.</param>
	/// <param name="InTargetName">Name of the target, part of the call's identity.</param>
	public static Random CreateGenerator(string InRpcName, string InTargetName)
	{
		// HashCode is randomised per process for string hashing, so it cannot be used here - the
		// whole point is that the derived seed is stable across runs. Combine explicitly instead.
		int CallSeed = Seed;
		CallSeed = CombineStable(CallSeed, StableHash(InRpcName));
		CallSeed = CombineStable(CallSeed, StableHash(InTargetName));

		return new Random(CallSeed);
	}

	/// <summary>
	/// Returns a jitter multiplier in [-1.0, 1.0] from a caller-owned generator.
	/// No shared state, so no lock and no cross-call interference.
	/// </summary>
	public static double NextSignedUnit(Random InGenerator)
	{
		ArgumentNullException.ThrowIfNull(InGenerator);

		return (InGenerator.NextDouble() * 2.0) - 1.0;
	}

	/// <summary>
	/// FNV-1a over the string's chars. Deterministic across processes and runs, unlike
	/// <see cref="string.GetHashCode()"/> which is randomised per process by design.
	/// </summary>
	private static int StableHash(string? InValue)
	{
		const uint OffsetBasis = 2166136261;
		const uint Prime = 16777619;

		uint Hash = OffsetBasis;

		if (InValue is not null)
		{
			foreach (char Character in InValue)
			{
				Hash = (Hash ^ Character) * Prime;
			}
		}

		return unchecked((int)Hash);
	}

	private static int CombineStable(int InLeft, int InRight)
	{
		unchecked
		{
			return (InLeft * 397) ^ InRight;
		}
	}

	private static void EnsureInitialized()
	{
		bool bShouldLog = false;
		int SeedToLog = 0;

		lock (SeedLock)
		{
			if (ActiveSeed is null)
			{
				int Resolved = Globals.Params.ParseValue("RpcRetryJitterSeed", NoSeedSupplied);

				if (Resolved == NoSeedSupplied)
				{
					// Nothing supplied - derive one and report it. TickCount may be 0 or negative;
					// both are valid seeds since the sentinel is out of band.
					Resolved = Environment.TickCount;
				}

				ActiveSeed = Resolved;
			}

			if (!bSeedLogged)
			{
				bSeedLogged = true;
				bShouldLog = true;
				SeedToLog = ActiveSeed.Value;
			}
		}

		// Logged outside the lock; Log can be slow and is not part of the critical section.
		if (bShouldLog)
		{
			Log.Info($"RPC retry jitter seed for this run: {SeedToLog}. "
				+ $"To reproduce these backoff timings exactly, pass -RpcRetryJitterSeed={SeedToLog}");
		}
	}
}
