// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	BoxSerialization.cpp: Out-of-line structured archive serializer for the core
	math box type.

	This lives in its own translation unit (rather than UnrealMath.cpp) because it
	pulls Serialization/StructuredArchive.h, which sits above the math types in the
	Core submodule layering.  UnrealMath.cpp is intended to stay at the low (math)
	layer; keeping the serialization glue here avoids dragging that higher-layer
	include down with it.
=============================================================================*/

#include "Math/Box.h"
#include "Serialization/StructuredArchive.h"

namespace UE::Math
{

template <typename T>
void operator<<(FStructuredArchiveSlot Slot, TBox<T>& Box)
{
	FStructuredArchiveRecord Record = Slot.EnterRecord();
	Record << SA_VALUE(TEXT("Min"), Box.Min) << SA_VALUE(TEXT("Max"), Box.Max) << SA_VALUE(TEXT("IsValid"), Box.IsValid);
}

} // namespace UE::Math

template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TBox<float>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TBox<double>&);
