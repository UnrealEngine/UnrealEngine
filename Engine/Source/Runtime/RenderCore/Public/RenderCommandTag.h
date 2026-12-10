// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Stats/Stats.h"

/** Tracks the render command executing on each thread, see FRenderCommandTag::GetCurrent. */
#ifndef UE_TRACK_CURRENT_RENDER_COMMAND_TAG
#define UE_TRACK_CURRENT_RENDER_COMMAND_TAG (DO_CHECK || DO_ENSURE)
#endif

////////////////////////////////////////////////////////////////////////////////////////////////////

enum class ERenderCommandCategory : uint8
{
	EnterTick, // Only allowed to execute when entering a tick from previous tick. Typically creating resources
	LoopTick,  // Allowed to be executed multiple times if rendering is looping the same tick
	LeaveTick, // Only allowed to be executed when leaving a tick to a new one. Typically releasing resources

	Unknown,   // Unknown category. Will not work with state stream path. ALWAYS LAST
};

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

	ERenderCommandCategory GetCategory() const
	{
		return Category;
	}

	/** Source file of the enqueue site. */
	const ANSICHAR* GetFile() const
	{
		return File;
	}

	/** Source line of the enqueue site. */
	int32 GetLine() const
	{
		return Line;
	}

	/** The command executing on the calling thread, or null outside one or when UE_TRACK_CURRENT_RENDER_COMMAND_TAG is off. */
#if UE_TRACK_CURRENT_RENDER_COMMAND_TAG
	static RENDERCORE_API const FRenderCommandTag* GetCurrent();
#else
	static FORCEINLINE const FRenderCommandTag* GetCurrent()
	{
		return nullptr;
	}
#endif

protected:
	FRenderCommandTag(const TCHAR* InName, TStatId InStatId, ERenderCommandCategory InCategory, const ANSICHAR* InFile, int32 InLine)
		: Name(InName)
		, StatId(InStatId)
		, Category(InCategory)
		, File(InFile)
		, Line(InLine)
	{}

private:
	friend class FRenderCommandTagScope;

	const TCHAR* Name;
	TStatId StatId;
	ERenderCommandCategory Category;
	mutable uint32 SpecId;
	const ANSICHAR* File;
	int32 Line;

#if UE_TRACK_CURRENT_RENDER_COMMAND_TAG
	/** Returns the previous current command. */
	static RENDERCORE_API const FRenderCommandTag* SetCurrent(const FRenderCommandTag* Tag);
#endif
};

/** Makes Tag the current render command on the calling thread while a command body runs. */
class FRenderCommandTagScope
{
public:
#if UE_TRACK_CURRENT_RENDER_COMMAND_TAG
	explicit FRenderCommandTagScope(const FRenderCommandTag& Tag)
		: Previous(FRenderCommandTag::SetCurrent(&Tag))
	{
	}

	~FRenderCommandTagScope()
	{
		FRenderCommandTag::SetCurrent(Previous);
	}

private:
	const FRenderCommandTag* Previous;
#else
	explicit FORCEINLINE FRenderCommandTagScope(const FRenderCommandTag&)
	{
	}
#endif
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
		static TRenderCommandTag Tag(Stat.GetStatId());
#else
		static TRenderCommandTag Tag({});
#endif

		return Tag;
	}

private:
	TRenderCommandTag(TStatId InStatId)
		: FRenderCommandTag(TSTR::TStr(), InStatId, TSTR::GetCategory(), TSTR::File(), TSTR::Line())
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
		static TRenderCommandTagNoMarker Tag;
		return Tag;
	}

private:
	TRenderCommandTagNoMarker()
		: FRenderCommandTag(TSTR::TStr(), TStatId(), TSTR::GetCategory(), TSTR::File(), TSTR::Line())
	{
	}
};

/** Declares a new render command tag type from a name. */
#define DECLARE_RENDER_COMMAND_TAG(Type, Name, ...) \
	struct UE_JOIN(TSTR_, Name, __LINE__) \
	{  \
		static const char* CStr() { return #Name; } \
		static const TCHAR* TStr() { return TEXT(#Name); } \
		static constexpr ERenderCommandCategory GetCategory() { return __VA_OPT__(ERenderCommandCategory::__VA_ARGS__;) ERenderCommandCategory::Unknown; } \
		static const ANSICHAR* File() { return __FILE__; } \
		static constexpr int32 Line() { return __LINE__; } \
	}; \
	using Type = TRenderCommandTag<UE_JOIN(TSTR_, Name, __LINE__)>;

#define DECLARE_RENDER_COMMAND_TAG_NOMARKER(Type, Name, ...) \
	struct UE_JOIN(TSTR_, Name, __LINE__) \
	{  \
		static const char* CStr() { return #Name; } \
		static const TCHAR* TStr() { return TEXT(#Name); } \
		static constexpr ERenderCommandCategory GetCategory() { return __VA_OPT__(ERenderCommandCategory::__VA_ARGS__;) ERenderCommandCategory::Unknown; } \
		static const ANSICHAR* File() { return __FILE__; } \
		static constexpr int32 Line() { return __LINE__; } \
	}; \
	using Type = TRenderCommandTagNoMarker<UE_JOIN(TSTR_, Name, __LINE__)>;

////////////////////////////////////////////////////////////////////////////////////////////////////
