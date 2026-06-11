// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IDetailsView.h"

class SWidget;
class UPropertyInterfaceBlueprint;

class FPropertyInterfaceDefaultValueView : public TSharedFromThis<FPropertyInterfaceDefaultValueView>
{
public:
	FPropertyInterfaceDefaultValueView(UPropertyInterfaceBlueprint* EditedStruct);

	void Initialize();

	virtual ~FPropertyInterfaceDefaultValueView();

	UPropertyInterfaceBlueprint* GetPropertyInterfaceBlueprint() const;

	TSharedPtr<SWidget> GetWidget() const;

private:

	/** Details view being used for viewing the Property Interface blueprint */
	TSharedPtr<IDetailsView> DetailsView;

	/** Property Interface blueprint that is being represented */
	const TWeakObjectPtr<UPropertyInterfaceBlueprint> PropertyInterfaceBlueprint;
};