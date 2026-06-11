// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class FPropertyInterfaceEditor;
class IDetailsView;

/** */
class SPropertyInterfaceView : public SCompoundWidget
{

public:
	SLATE_BEGIN_ARGS( SPropertyInterfaceView ){}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedPtr<FPropertyInterfaceEditor> InBlueprintEditor);
	virtual ~SPropertyInterfaceView();

private:

	TWeakPtr<FPropertyInterfaceEditor> BlueprintEditor;
	TSharedPtr<IDetailsView> PropertyView;
};
