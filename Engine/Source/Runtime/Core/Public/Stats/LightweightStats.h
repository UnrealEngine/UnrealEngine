// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"
#include "CoreGlobals.h"
#include "Misc/Build.h"
#include "StatsCommon.h"

#ifndef UE_USE_LIGHTWEIGHT_STATS
#define UE_USE_LIGHTWEIGHT_STATS (!STATS && ENABLE_STATNAMEDEVENTS)
#endif

#if UE_USE_LIGHTWEIGHT_STATS

#include "AutoRTFM/AutoRTFM.h"
#include "Math/Color.h"
#include "Stats/HitchTrackingStatScope.h"

struct TStatId
{
	const PROFILER_CHAR* StatString;

	FORCEINLINE constexpr TStatId()
		: StatString(nullptr)
	{
	}

	FORCEINLINE constexpr TStatId(const PROFILER_CHAR* InString)
		: StatString(InString)
	{
	}

	FORCEINLINE constexpr bool IsValidStat() const
	{
		return StatString != nullptr;
	}

	FORCEINLINE constexpr bool operator==(TStatId Other) const
	{
		return StatString == Other.StatString;
	}

	FORCEINLINE constexpr bool operator!=(TStatId Other) const
	{
		return StatString != Other.StatString;
	}
};

namespace UE::Stats::Private
{
	// We cannot add members to TStatId as one is stored per uobject which results in a large memory overhead,
	// so instead we utilze a proxy object internally that can implictly convert back into a TStatId when needed.
	struct TStatIdProxy
	{
		TStatId StatId;
		const PROFILER_CHAR* Group = nullptr;
		EStatFlags Flags = EStatFlags::None;

		constexpr TStatIdProxy() = default;

		// Allow implicit conversions from nullptr to support conditional scopes
		constexpr TStatIdProxy(TYPE_OF_NULLPTR)
		{
		}

		constexpr explicit TStatIdProxy(const PROFILER_CHAR* InString, const PROFILER_CHAR* InGroup = nullptr, EStatFlags InFlags = EStatFlags::None)
			: StatId(InString)
			, Group(InGroup)
			, Flags(InFlags)
		{
		}

		// Allow implicit conversions to TStatId to keep macros like GET_STATID compatible
		// with code that takes a TStatId.
		constexpr operator TStatId() const
		{
			return StatId;
		}
	};
} // namespace UE::Stats::Private

class FScopeCycleCounter
{
public:
	FORCEINLINE FScopeCycleCounter(TStatId InStatId, EStatFlags StatFlags, bool bAlways = false)
		:
#if USE_LIGHTWEIGHT_STATS_FOR_HITCH_DETECTION && USE_HITCH_DETECTION
		StatScope(InStatId.StatString),
#endif

		bPop(false)
	{
		if (GCycleStatsShouldEmitNamedEvents &&
			InStatId.IsValidStat() &&
			(GShouldEmitVerboseNamedEvents || !EnumHasAnyFlags(StatFlags, EStatFlags::Verbose)))
		{
			// Memory validation disabled as this is hot code.
			UE_AUTORTFM_OPEN_NO_VALIDATION
			{
				bPop = true;
				FPlatformMisc::BeginNamedEvent(FColor(0), InStatId.StatString);
			};
			AutoRTFM::PushOnAbortHandler(this, []() { FPlatformMisc::EndNamedEvent(); });
		}
	}

	FORCEINLINE FScopeCycleCounter(TStatId InStatId, bool bAlways = false)
		: FScopeCycleCounter(InStatId, EStatFlags::None, bAlways)
	{
	}

	FORCEINLINE explicit FScopeCycleCounter(const UE::Stats::Private::TStatIdProxy& InStatIdProxy)
		: FScopeCycleCounter(InStatIdProxy.StatId, InStatIdProxy.Flags, false)
	{
	}

	FORCEINLINE ~FScopeCycleCounter()
	{
		AutoRTFM::PopOnAbortHandler(this);

		// Memory validation disabled as this is hot code.
		UE_AUTORTFM_OPEN_NO_VALIDATION
		{
			if (bPop)
			{
				FPlatformMisc::EndNamedEvent();
			}
		};
	}
private:
#if USE_LIGHTWEIGHT_STATS_FOR_HITCH_DETECTION && USE_HITCH_DETECTION
	UE::Stats::FHitchTrackingStatScope StatScope;
#endif
	bool bPop;
};

// ----------------------------------------------------------------
// Internal Helpers
// ----------------------------------------------------------------
namespace UE::Stats::Private
{
	// Fallback stat data for StatId's that don't have a custom stat struct defined.
	struct FDefaultStatData
	{
		static constexpr const PROFILER_CHAR* GetGroup()
		{
			return nullptr;
		}
		static constexpr EStatFlags GetFlags()
		{
			return EStatFlags::None;
		}
	};

	template<typename StatDataType, bool AllowDefault, typename = void>
	struct TStatDataHelper
	{
		// This error means a DECLARE_* macro is missing for this stat for this compile configuration.
		// The Declaration macros can be found in Stats.h.
		static_assert(AllowDefault, "Default StatId not permitted. Please provide a declaration for this stat via one of the DECLARE_ Stat macros.");
		using Type = FDefaultStatData;
	};
	// If StatDataType is a complete type such that we can call sizeof on it, this specialization is used
	template<typename StatDataType, bool AllowDefault>
	struct TStatDataHelper<StatDataType, AllowDefault, std::void_t<decltype(sizeof(StatDataType))>>
	{
		using Type = StatDataType;
	};

	// Helper defined as either the custom stat data struct if it's defined, or the default (FDefaultStatData).
	template<typename StatDataType, bool AllowDefault>
	using TStatDataType = typename TStatDataHelper<StatDataType, AllowDefault>::Type;


	template<typename AllowDefaultStatToken, typename = void>
	struct TAllowDefaultStatHelper
	{
		static constexpr bool Value = false;
	};
	template<typename AllowDefaultStatToken>
	struct TAllowDefaultStatHelper<AllowDefaultStatToken, std::void_t<decltype(sizeof(AllowDefaultStatToken))>>
	{
		// A token has been defined for this stat, so it's allowed.
		static constexpr bool Value = true;
	};

	// Determines if falling back to FDefaultStatData is valid for a given stat.
	// To be allowed, INTERNAL_ALLOW_DEFAULT_STAT must be defined for the stat.
	template<typename AllowDefaultStatToken>
	constexpr bool AllowDefaultForStat = TAllowDefaultStatHelper<AllowDefaultStatToken>::Value;

	template<typename StatDataType>
	constexpr TStatIdProxy MakeStatId(const PROFILER_CHAR* StatName)
	{
		return TStatIdProxy(StatName, StatDataType::GetGroup(), StatDataType::GetFlags());
	}
} // namespace UE::Stats::Private

// ----------------------------------------------------------------
// Helper Macros
// ----------------------------------------------------------------

// Specifies that a custom FStat struct doesn't need to be defined for this stat and we can fallback to the default.
// This is for internal use only currently.
#define UE_INTERNAL_ALLOW_DEFAULT_STAT(Stat)\
	struct FAllowDefaultStat_##Stat{};

// Returns either the custom stat data struct for a stat, or FDefaultStatData if one doesn't exist.
#define UE_INTERNAL_GET_STATDATA(Stat)\
	UE::Stats::Private::TStatDataType<struct FStat_##Stat, UE::Stats::Private::AllowDefaultForStat<struct FAllowDefaultStat_##Stat>>

// Returns either the custom stat data struct for a stat, or FDefaultStatData if one doesn't exist.
// This version will not emit a compilation error if a default is not allowed to handled special cases.
#define UE_INTERNAL_GET_STATDATA_ALLOW_DEFAULT(Stat)\
	UE::Stats::Private::TStatDataType<struct FStat_##Stat, true>

// Helper to evaluate if a stat is marked as verbose.
#define UE_IS_STAT_VERBOSE(Stat)\
	EnumHasAnyFlags(UE_INTERNAL_GET_STATDATA(Stat)::GetFlags(), EStatFlags::Verbose)

#define UE_IS_STAT_VERBOSE_ALLOW_DEFAULT(Stat)\
	EnumHasAnyFlags(UE_INTERNAL_GET_STATDATA_ALLOW_DEFAULT(Stat)::GetFlags(), EStatFlags::Verbose)

#elif !STATS // UE_USE_LIGHTWEIGHT_STATS

struct TStatId {};

class FScopeCycleCounter
{
public:
	inline FScopeCycleCounter(TStatId, EStatFlags, bool bAlways = false)
	{
	}
	inline FScopeCycleCounter(TStatId, bool bAlways = false)
	{
	}
};
#endif // UE_USE_LIGHTWEIGHT_STATS
