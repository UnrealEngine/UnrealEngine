// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	ColorSerialization.cpp: Out-of-line structured archive serializers for the
	core color types.

	These live in their own translation unit (rather than Color.cpp) because they
	pull Serialization/StructuredArchive.h, which sits above the math types in the
	Core submodule layering.  Color.cpp is intended to stay at the low (math)
	layer; keeping the serialization glue here avoids dragging that higher-layer
	include down with it.
=============================================================================*/

#include "Math/Color.h"
#include "Serialization/StructuredArchive.h"

void operator<<(FStructuredArchiveSlot Slot, FLinearColor& Color)
{
	FStructuredArchiveRecord Record = Slot.EnterRecord();
	Record << SA_VALUE(TEXT("R"), Color.R) << SA_VALUE(TEXT("G"), Color.G) << SA_VALUE(TEXT("B"), Color.B) << SA_VALUE(TEXT("A"), Color.A);
}


void operator<<(FStructuredArchiveSlot Slot, FColor& Color)
{
	Slot << Color.DWColor();
}
