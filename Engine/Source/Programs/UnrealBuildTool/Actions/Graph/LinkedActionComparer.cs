// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.IO.Hashing;
using System.Runtime.InteropServices;

namespace UnrealBuildTool;

internal class LinkedActionComparer : Comparer<LinkedAction>
{
	public LinkedActionComparer(long seed)
	{
		_hasher = new(seed);
	}

	public override int Compare(LinkedAction? a, LinkedAction? b)
	{
		Debug.Assert(a is not null);
		Debug.Assert(b is not null);

		if (a.SortIndex != b.SortIndex)
		{
			return Math.Sign(a.SortIndex - b.SortIndex);
		}

		if (a.HighPriority != b.HighPriority)
		{
			return b.HighPriority - a.HighPriority;
		}

		// Primary sort criteria is total number of dependent actions, up to max depth.
		if (b.NumTotalDependentActions != a.NumTotalDependentActions)
		{
			return Math.Sign(b.NumTotalDependentActions - a.NumTotalDependentActions);
		}

		// Secondary sort criteria is a hash of the inputs based on the given seed.
		// This is to accommodate cache population, where different hosts can run different actions first
		// and be more likely to get cache hits for later actions.
		ulong hashA = GetCachedSeededActionHash(a);
		ulong hashB = GetCachedSeededActionHash(b);
		return Comparer<ulong>.Default.Compare(hashA, hashB);
	}

	private readonly XxHash3 _hasher;

	/// <summary>
	/// Sorting calls Compare O(n log n) times, so hash each action's command line once rather than on every comparison
	/// </summary>
	private readonly Dictionary<LinkedAction, ulong> _hashCache = [];

	private ulong GetCachedSeededActionHash(LinkedAction action)
	{
		ref ulong hash = ref CollectionsMarshal.GetValueRefOrAddDefault(_hashCache, action, out bool exists);
		if (!exists)
		{
			hash = GetSeededActionHash(action);
		}
		return hash;
	}

	/// <summary>
	/// Deliberately separate from ActionHasher as it introduces variance that is desired here but not there.
	/// </summary>
	private ulong GetSeededActionHash(LinkedAction action)
	{
		// Some action types (ClangSpecificFileAction, VCSpecificFileAction) inherit from Action but don't actually
		// follow the contract of IAction - they're basically templates that get put into the action graph anyway.
		// In the long term, they shouldn't be in the graph because they're not executable actions, but for now,
		// we can sort them in any arbitrary order because they can never execute so ordering is moot.
		if (action.CommandPath?.FullName is null || action.CommandArguments is null || action.CommandVersion is null)
		{
			return 0;
		}

		_hasher.Reset();
		_hasher.Append(MemoryMarshal.AsBytes(action.CommandPath.FullName.AsSpan()));
		_hasher.Append(MemoryMarshal.AsBytes(action.CommandArguments.AsSpan()));
		_hasher.Append(MemoryMarshal.AsBytes(action.CommandVersion.AsSpan()));
		return _hasher.GetCurrentHashAsUInt64();
	}
}
