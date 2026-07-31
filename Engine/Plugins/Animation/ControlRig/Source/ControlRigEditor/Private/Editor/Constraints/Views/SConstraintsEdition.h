// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FUICommandList;
class SExpandableArea;

namespace UE::ControlRigEditor
{
class FConstraintsDisplayModeViewModel;
struct FConstraintsViewModels;

/** Root widget for editing and viewing constraints in the constraints window. */
class SConstraintsEdition : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SConstraintsEdition){}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const FConstraintsViewModels& InViewModels, const TSharedRef<FUICommandList>& InCommandList);
	
private:
	
	/** Widget displaying the list area. Needed to expand when something becomes selected in the list due to a user action.  */
	TSharedPtr<SExpandableArea> ListArea;
	
	void OnRequestShowListArea() const;
};
}


