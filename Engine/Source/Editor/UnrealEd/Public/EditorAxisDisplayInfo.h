// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/AxisDisplayInfo.h"

class FEditorAxisDisplayInfo final : public IAxisDisplayInfo
{
public:

	FEditorAxisDisplayInfo();
	virtual ~FEditorAxisDisplayInfo() = default;

	virtual FText GetAxisDisplayName(EAxisList::Type Axis) override;

	virtual FText GetAxisDisplayNameShort(EAxisList::Type Axis) override;

	virtual FLinearColor GetAxisColor(EAxisList::Type Axis) override;

	virtual bool UseForwardRightUpDisplayNames() override;

private:

	TOptional<bool> bUseForwardRightUpDisplayNames;

};
