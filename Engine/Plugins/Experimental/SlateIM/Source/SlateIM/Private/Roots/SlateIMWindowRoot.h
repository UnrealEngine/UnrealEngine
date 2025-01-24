// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISlateIMRoot.h"

class SWindow;

class FSlateIMWindowRoot : public ISlateIMRoot
{
	SLATE_IM_TYPE_DATA(FSlateIMWindowRoot, ISlateIMRoot)

public:
	FSlateIMWindowRoot(TSharedRef<SWindow> Window);
	virtual ~FSlateIMWindowRoot() override;

	virtual void UpdateRoot(const FStringView& Title, FVector2f Offset, FVector2f Size) override;
	virtual void UpdateChild(TSharedRef<SWidget> Child, const FSlateIMSlotData& AlignmentData) override;
	virtual bool IsVisible() const override;
	
private:
	TWeakPtr<SWindow> RootWindow;

};
