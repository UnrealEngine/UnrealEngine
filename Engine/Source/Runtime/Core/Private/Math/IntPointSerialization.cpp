// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	IntPointSerialization.cpp: Out-of-line structured archive serializer for the
	core math integer point type.

	This lives in its own translation unit (rather than UnrealMath.cpp) because it
	pulls Serialization/StructuredArchive.h, which sits above the math types in the
	Core submodule layering.  UnrealMath.cpp is intended to stay at the low (math)
	layer; keeping the serialization glue here avoids dragging that higher-layer
	include down with it.
=============================================================================*/

#include "Math/IntPoint.h"
#include "Serialization/StructuredArchive.h"

namespace UE::Math
{

template <typename IntType>
void operator<<(FStructuredArchiveSlot Slot, TIntPoint<IntType>& Point)
{
	FStructuredArchiveRecord Record = Slot.EnterRecord();
	Record << SA_VALUE(TEXT("X"), Point.X) << SA_VALUE(TEXT("Y"), Point.Y);
}

} // namespace UE::Math

// Instantiated for every integer type TIntPoint specializes ToString for, since those are the
// widths the type is intended to be used at.
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntPoint<int8>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntPoint<int16>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntPoint<int32>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntPoint<int64>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntPoint<uint8>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntPoint<uint16>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntPoint<uint32>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntPoint<uint64>&);
