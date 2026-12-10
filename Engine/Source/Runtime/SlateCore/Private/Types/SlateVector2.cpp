// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Types/SlateVector2.h"
#include "UObject/ObjectVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SlateVector2)

bool FDeprecateSlateVector2D::Serialize(FStructuredArchive::FSlot Slot)
{
	// Always serialize as a FVector2f
	Slot << static_cast<FVector2f&>(*this);
	return true;
}

bool FDeprecateSlateVector2D::SerializeFromMismatchedTag(const struct FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	if (Tag.GetType().IsStruct(NAME_Vector2d))
	{
		FVector2d OldVector;
		Slot << OldVector;
		*this = UE::Slate::CastToVector2f(OldVector);
		return true;
	}
	else if (Tag.GetType().IsStruct(NAME_Vector2f))
	{
		FVector2f OldVector;
		Slot << OldVector;
		*this = OldVector;
		return true;
	}
	else if (Tag.GetType().IsStruct(NAME_Vector2D))
	{
		if (Slot.GetUnderlyingArchive().UEVer() < EUnrealEngineObjectUE5Version::LARGE_WORLD_COORDINATES)
		{
			FVector2f OldVector;
			Slot << OldVector;
			*this = OldVector;
			return true;
		}
		else
		{
			FVector2d OldVector;
			Slot << OldVector;
			*this = UE::Slate::CastToVector2f(OldVector);
			return true;
		}
	}

	return false;
}
