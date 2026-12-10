// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	IntVectorSerialization.cpp: Out-of-line structured archive serializers for the
	core math integer vector types.

	These live in their own translation unit (rather than UnrealMath.cpp) because
	they pull Serialization/StructuredArchive.h, which sits above the math types in
	the Core submodule layering.  UnrealMath.cpp is intended to stay at the low
	(math) layer; keeping the serialization glue here avoids dragging that
	higher-layer include down with it.
=============================================================================*/

#include "Math/IntVector.h"
#include "Serialization/StructuredArchive.h"

namespace UE::Math
{

template <typename IntType>
void operator<<(FStructuredArchiveSlot Slot, TIntVector2<IntType>& Vector)
{
	FStructuredArchiveRecord Record = Slot.EnterRecord();
	Record << SA_VALUE(TEXT("X"), Vector.X);
	Record << SA_VALUE(TEXT("Y"), Vector.Y);
}

template <typename IntType>
void operator<<(FStructuredArchiveSlot Slot, TIntVector3<IntType>& Vector)
{
	FStructuredArchiveRecord Record = Slot.EnterRecord();
	Record << SA_VALUE(TEXT("X"), Vector.X);
	Record << SA_VALUE(TEXT("Y"), Vector.Y);
	Record << SA_VALUE(TEXT("Z"), Vector.Z);
}

template <typename IntType>
void operator<<(FStructuredArchiveSlot Slot, TIntVector4<IntType>& Vector)
{
	FStructuredArchiveRecord Record = Slot.EnterRecord();
	Record << SA_VALUE(TEXT("X"), Vector.X);
	Record << SA_VALUE(TEXT("Y"), Vector.Y);
	Record << SA_VALUE(TEXT("Z"), Vector.Z);
	Record << SA_VALUE(TEXT("W"), Vector.W);
}

} // namespace UE::Math

// Instantiated for the integer widths MathFwd.h declares aliases for.
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector2<int32>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector2<int64>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector2<uint32>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector2<uint64>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector3<int32>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector3<int64>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector3<uint32>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector3<uint64>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector4<int32>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector4<int64>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector4<uint32>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TIntVector4<uint64>&);
