// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/SCompoundWidget.h"

class FRCSetAssetByPathBehaviorModelNew;
class UClass;
class URCSetAssetByPathBehaviorNew;

class SRCBehaviorSetAssetByPathNew : public  SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SRCBehaviorSetAssetByPathNew)
		{}
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs, TSharedRef<FRCSetAssetByPathBehaviorModelNew> InBehaviourItem);

private:
	/** Called when the Internal/External button are pressed */
	void OnInternalExternalSwitchWidgetPressed(bool bInIsInternal) const;

	/** Return the color of the External widget */
	FSlateColor GetExternalWidgetColor() const;

	/** Return the color of the Internal widget */
	FSlateColor GetInternalWidgetColor() const;

private:
	/** The Behaviour (UI model) associated with us */
	TWeakPtr<const FRCSetAssetByPathBehaviorModelNew> SetAssetByPathWeakPtr;

	/** The PathBehaviour associated with us */
	TWeakObjectPtr<URCSetAssetByPathBehaviorNew> PathBehaviour;
};
