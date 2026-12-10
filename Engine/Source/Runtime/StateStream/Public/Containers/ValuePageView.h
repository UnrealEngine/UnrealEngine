// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Entity/EntityStreamConstants.h"
#include "HAL/PlatformMisc.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/AlignmentTemplates.h"
#include <type_traits>

#if defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#endif

namespace UE::StateStream::Private
{

/** Entities per value page: one word of entity bits, so a page's entities are one uint64 mask */
inline constexpr int32 ValuePageSize = 1 << ValuePageShift;
static_assert(ValuePageShift == 6, "A value page's entities are one 64-bit mask");

/** Every entity of a value page */
inline constexpr uint64 AllPageEntities = ~0ull;

/** The slot of an entity among the entities of EntityMask, in entity order */
FORCEINLINE int32 GetMaskRank(const uint64 EntityMask, const int32 LocalEntity)
{
	return static_cast<int32>(FMath::CountBits64(EntityMask & ((1ull << LocalEntity) - 1)));
}

/** Values up to NumValues, the new ones unset when trivially copyable (their reader assigns them first), else
 *  default-constructed. Never shrinks. */
template<typename ValueType>
FORCEINLINE void GrowConstructedValues(TArray<ValueType>& Values, const int32 NumValues)
{
	if constexpr (std::is_trivially_copyable_v<ValueType>)
	{
		Values.SetNumUninitialized(NumValues, EAllowShrinking::No);
	}
	else
	{
		Values.SetNum(NumValues, EAllowShrinking::No);
	}
}

/** Exactly ViewMask's values of a value page, one after the other in entity order: an entity's slot is its rank in the mask.
 *  A view of a tick's or a frame's values (TValueDataArray), or a base's values (TValuePageData); or of 64 page indices'
 *  pages, a page for an entity (TValuePageArray). */
template<typename ValueType>
struct TValuePageView
{
	ValueType* ViewValues = nullptr;
	uint64 ViewMask = 0;

	/** The entity's value, null when the view holds none */
	FORCEINLINE ValueType* FindEntityValue(const int32 LocalEntity) const
	{
		return (ViewMask & (1ull << LocalEntity)) ? ViewValues + GetMaskRank(ViewMask, LocalEntity) : nullptr;
	}

	/** The value of an entity of ViewMask */
	FORCEINLINE ValueType& GetWritableValue(const int32 LocalEntity) const
	{
		return ViewValues[GetMaskRank(ViewMask, LocalEntity)];
	}
};

/** CopiedMask's values from one view to another, both holding them: a run of consecutive entities at a time, consecutive
 *  slots in both. A trivially copyable run of 4 values or more is one Memcpy. */
template<typename ValueType>
FORCEINLINE void CopyViewValues(const TValuePageView<ValueType>& FromView, const TValuePageView<ValueType>& ToView, const uint64 CopiedMask)
{
	for (uint64 Bits = CopiedMask; Bits;)
	{
		const int32 LocalEntity = static_cast<int32>(FMath::CountTrailingZeros64(Bits));
		const int32 RunLength = static_cast<int32>(FMath::CountTrailingZeros64(~(Bits >> LocalEntity)));
		ValueType* const ToValues = ToView.ViewValues + GetMaskRank(ToView.ViewMask, LocalEntity);
		const ValueType* const FromValues = FromView.ViewValues + GetMaskRank(FromView.ViewMask, LocalEntity);
		if constexpr (std::is_trivially_copyable_v<ValueType>)
		{
			if (RunLength >= 4)
			{
				FMemory::Memcpy(ToValues, FromValues, sizeof(ValueType) * RunLength);
			}
			else
			{
				for (int32 Index = 0; Index < RunLength; ++Index)
				{
					ToValues[Index] = FromValues[Index];
				}
			}
		}
		else
		{
			for (int32 Index = 0; Index < RunLength; ++Index)
			{
				ToValues[Index] = FromValues[Index];
			}
		}
		Bits &= RunLength == 64 ? 0 : ~(((1ull << RunLength) - 1) << LocalEntity);
	}
}

/** Ask for ownership of the lines of RangeBytes from RangeStart, ahead of writes: a write to a line another core holds waits
 *  for it, a prefetch for write starts that early. UE's Prefetch reads. */
FORCEINLINE void PrefetchWriteRange(const void* const RangeStart, const SIZE_T RangeBytes)
{
	// From the line holding the first byte, so an unaligned range's last line is not missed
	const char* const RangeEnd = static_cast<const char*>(RangeStart) + RangeBytes;
	for (const char* Line = AlignDown(static_cast<const char*>(RangeStart), PLATFORM_CACHE_LINE_SIZE); Line < RangeEnd; Line += PLATFORM_CACHE_LINE_SIZE)
	{
#if defined(__clang__) || defined(__GNUC__)
		__builtin_prefetch(Line, 1);
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
		_m_prefetchw(Line);
#else
		FPlatformMisc::Prefetch(Line);
#endif
	}
}

} // namespace UE::StateStream::Private
