// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringFwd.h"
#include "Math/MathFwd.h"
#include "Misc/SlateIMTypeChecking.h"
#include "Templates/SharedPointer.h"

struct FSlateIMSlotData;
class SWidget;

class ISlateIMRoot : public ISlateIMTypeChecking
{
public:
	virtual void UpdateRoot(const FStringView& Title, FVector2f Offset, FVector2f Size) = 0;
	virtual void UpdateChild(TSharedRef<SWidget> Child, const FSlateIMSlotData& AlignmentData) = 0;
	virtual bool IsVisible() const = 0;
};
