// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Stats/Stats.h"

////////////////////////////////////////////////////////////////////////////////////////////////////

class FRenderCommandTag
{
public:
	const TCHAR* GetName() const
	{
		return Name;
	}

	TStatId GetStatId() const
	{
		return StatId;
	}

	uint32& GetSpecId() const
	{
		return SpecId;
	}

protected:
	FRenderCommandTag(const TCHAR* InName, TStatId InStatId)
		: Name(InName)
		, StatId(InStatId)
	{}

private:
	const TCHAR* Name;
	TStatId StatId;
	mutable uint32 SpecId;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

DECLARE_STATS_GROUP(TEXT("Render Thread Commands"), STATGROUP_RenderThreadCommands, STATCAT_Advanced);

////////////////////////////////////////////////////////////////////////////////////////////////////
/** Type that contains profiler data necessary to mark up render commands for various profilers. */

template <typename TSTR>
class TRenderCommandTag : public FRenderCommandTag
{
public:
	static const TRenderCommandTag& Get()
	{
#if STATS
		struct FStatData
		{
			typedef FStatGroup_STATGROUP_RenderThreadCommands TGroup;
			static inline const char* GetStatName()
			{
				return TSTR::CStr();
			}
			static inline const TCHAR* GetDescription()
			{
				return TSTR::TStr();
			}
			static inline EStatDataType::Type GetStatType()
			{
				return EStatDataType::ST_int64;
			}
			static inline bool IsClearEveryFrame()
			{
				return true;
			}
			static inline bool IsCycleStat()
			{
				return true;
			}
			static inline FPlatformMemory::EMemoryCounterRegion GetMemoryRegion()
			{
				return FPlatformMemory::MCR_Invalid;
			}
		};
		static FThreadSafeStaticStat<FStatData> Stat;
		static TRenderCommandTag Tag(TSTR::TStr(), Stat.GetStatId());
#else
		static TRenderCommandTag Tag(TSTR::TStr(), TStatId());
#endif

		return Tag;
	}

private:
	TRenderCommandTag(const TCHAR* InName, TStatId InStatId)
		: FRenderCommandTag(InName, InStatId)
	{}
};

////////////////////////////////////////////////////////////////////////////////////////////////////
/** Type that contains profiler data necessary to mark up render commands for various profilers. */

template <typename TSTR>
class TRenderCommandTagNoMarker : public FRenderCommandTag
{
public:
	static const TRenderCommandTagNoMarker& Get()
	{
		static TRenderCommandTagNoMarker Tag(TSTR::TStr(), TStatId());
		return Tag;
	}

private:
	TRenderCommandTagNoMarker(const TCHAR* InName, TStatId InStatId)
		: FRenderCommandTag(InName, TStatId())
	{
	}
};


/** Declares a new render command tag type from a name. */
#define DECLARE_RENDER_COMMAND_TAG(Type, Name) \
	struct UE_JOIN(TSTR_, Name, __LINE__) \
	{  \
		static const char* CStr() { return #Name; } \
		static const TCHAR* TStr() { return TEXT(#Name); } \
	}; \
	using Type = TRenderCommandTag<UE_JOIN(TSTR_, Name, __LINE__)>;

#define DECLARE_RENDER_COMMAND_TAG_NOMARKER(Type, Name) \
	struct UE_JOIN(TSTR_, Name, __LINE__) \
	{  \
		static const char* CStr() { return #Name; } \
		static const TCHAR* TStr() { return TEXT(#Name); } \
	}; \
	using Type = TRenderCommandTagNoMarker<UE_JOIN(TSTR_, Name, __LINE__)>;

////////////////////////////////////////////////////////////////////////////////////////////////////
