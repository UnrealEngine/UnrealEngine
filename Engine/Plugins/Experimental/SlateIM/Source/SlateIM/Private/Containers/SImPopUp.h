// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISlateIMContainer.h"
#include "Widgets/Input/SMenuAnchor.h"

class SBox;

class SLATEIM_API SImPopUp : public SMenuAnchor, public ISlateIMContainer
{
	SLATE_DECLARE_WIDGET(SImPopUp, SMenuAnchor)
	SLATE_IM_TYPE_DATA(SImPopUp, ISlateIMContainer)
	
public:
	void Construct(const FArguments& InArgs);
	
	virtual int32 GetNumChildren() override;
	virtual FSlateIMChild GetChild(int32 Index) override;
	virtual void UpdateChild(FSlateIMChild Child, int32 Index, const FSlateIMSlotData& AlignmentData) override;

	virtual FSlateIMChild GetContainer() override
	{
		return AsShared();
	}

	virtual void RemoveUnusedChildren(int32 LastUsedChildIndex) override;

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

private:
	TSharedPtr<SBox> ChildBox;
};
