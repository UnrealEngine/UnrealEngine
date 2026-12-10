// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreTypes.h"
#include "Hash/Fnv.h"
#include "Stats/StatsCommon.h"

#ifndef UE_STATS_ALLOW_PER_THREAD_IGNORELIST
// TODO: support in regular stats as well.
#define UE_STATS_ALLOW_PER_THREAD_IGNORELIST UE_USE_LIGHTWEIGHT_STATS
#endif

/**
 * This is an internal API that allows individual stats or groups to be ignored on certain threads such that they will not be emitted to profilers.
 * 
 * The primary use case for this is to silence super verbose stats when they're only a problem on certain threads but still desired on others.
 * Marking stats as Verbose or removing them entirely is still preferred before utilizing this system as there is a slight cost that 
 * scales with the number of ignored stats (only while named events are enabled).
 * 
 * The per-thread ignore lists can be configured per platform as they are read from the *Engine.ini file. See InitializeIgnoreList for details.
 */
#if UE_STATS_ALLOW_PER_THREAD_IGNORELIST
#include <atomic>

namespace UE::Stats
{
	namespace Private
	{
		// Inverted filter: ignored names clear their mask bits. All bits are set until publication, so no scopes are ignored.
		extern CORE_API std::atomic<uint64> GStatIgnoreBloomBits;

		constexpr uint64 GetStatIgnoreBloomMask(uint32 Hash)
		{
			// With 4 hashes, the collision chance is around 1/1678. The number of ignored stats/groups is typically quite low
			// so this is more than acceptable. The cost of a collision is a potential false positive which just means we do the slow check.
			return (uint64{1} << (Hash & 63)) | (uint64{1} << ((Hash >> 8) & 63)) |
				(uint64{1} << ((Hash >> 16) & 63)) | (uint64{1} << ((Hash >> 24) & 63));
		}

		bool CORE_API IsStatOrGroupIgnoredOnCurrentThreadSlow(uint32 StatNameHash, uint32 GroupNameHash);
	}

	/**
	 * Loads the ignored stats/groups from the engine config and initializes the ignore list.
	 * IsStatIgnored/IsStatOrGroupIgnored will always return false until this initialization has occured.
	 * 
	 * Example config setup:
	 * [Stats.PerThreadIgnoreList]
	 * IgnoreListEnabled=true ; enable the system
	 * IgnoredStats=STAT_MyStat:GameThread|RenderingThread ; ignore STAT_MyStat on the GameThread and RenderingThread.
	 * +IgnoredStats=STAT_MyOtherStat:RhiThread
	 * IgnoredGroups=STATGROUP_Object:AsyncLoadingThread ; Ignore this entire group on the AsyncLoadingThread.
	 * +IgnoredGroups=STATGROUP_ObjectVerbose:AsyncLoadingThread
	 * 
	 * See NamedThreadMap in StatIgnoreList.cpp for the full list of valid threads.
	 */
	void InitializeIgnoreList();

	/**
	 * Returns true if the stat is ignored on this thread.
	 * May return false for an ignored stat/group on startup if the ignore list hasn't been populated yet.
	 * 
	 * NOTE: This API is only meant to be called internally by the various STAT macros.
	 * 
	 * The stat is identified by the FNV1a hash of its name rather than the raw string for sake of performance.
	 * You can use UE::HashStringFNV1a32 to generate this hash, or use UE_STATS_HASH_NAME to calculate it at compile time.
	 * 
	 * @param StatNameHash: The 32-bit FNV1a hash of the stat name.
	 * @param GroupNameHash: The 32-bit FNV1a hash of the group name this stat is part of, or 0 to skip checking the group.
	 */
	FORCEINLINE bool IsStatOrGroupIgnoredOnCurrentThread(uint32 StatNameHash, uint32 GroupNameHash = 0)
	{
		// The general case is the vast majority of stats/groups will not be ignored, so we can avoid the map lookup
		// for most scopes by using a bloom filter to quickly test if a stat/group _may_ be ignored or not.
		const uint64 Bits = Private::GStatIgnoreBloomBits.load(std::memory_order_acquire);
		// Note that because we call this with the hashes computed at compile time, the masks are as well.
		const uint64 StatMask = Private::GetStatIgnoreBloomMask(StatNameHash);
		const uint64 GroupMask = Private::GetStatIgnoreBloomMask(GroupNameHash);
		const bool StatCandidate = (Bits & StatMask) == 0;
		const bool GroupCandidate = GroupNameHash != 0 && (Bits & GroupMask) == 0;
		return (StatCandidate | GroupCandidate) && Private::IsStatOrGroupIgnoredOnCurrentThreadSlow(StatNameHash, GroupNameHash);
	}

} // namespace UE::Stats
#endif // UE_STATS_ALLOW_PER_THREAD_IGNORELIST

#if UE_STATS_ALLOW_PER_THREAD_IGNORELIST
	// Hashes the name at compile time.
	#define UE_STATS_HASH_NAME(Name)\
		UE::HashStringFNV1a<uint32>(TEXT(#Name))
#else
	#define UE_STATS_HASH_NAME(Name) uint32(0)
#endif
