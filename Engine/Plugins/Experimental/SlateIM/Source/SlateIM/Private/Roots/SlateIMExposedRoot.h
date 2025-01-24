// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISlateIMRoot.h"

class SBox;

class FSlateIMExposedRoot : public ISlateIMRoot
{
	SLATE_IM_TYPE_DATA(FSlateIMExposedRoot, ISlateIMRoot)

public:
	FSlateIMExposedRoot();
	virtual ~FSlateIMExposedRoot() override;

	virtual void UpdateRoot(const FStringView& Title, FVector2f Offset, FVector2f Size) override;
	virtual void UpdateChild(TSharedRef<SWidget> Child, const FSlateIMSlotData& AlignmentData) override;
	virtual bool IsVisible() const override { return true; }

	TSharedRef<SWidget> GetExposedWidget() const;
	
private:
	TSharedPtr<SBox> ExposedWidget;

};
