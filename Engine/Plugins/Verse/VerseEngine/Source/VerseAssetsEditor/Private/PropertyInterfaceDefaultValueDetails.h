// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailCustomization.h"
#include "Styling/SlateTypes.h"

class UPropertyInterfaceBlueprint;
class FPropertyInterfaceDefaultValueView;

class FPropertyInterfaceDefaultValueDetails : public IDetailCustomization
{
public:
	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<IDetailCustomization> MakeInstance(TWeakPtr<FPropertyInterfaceDefaultValueView> InDefaultValueView)
	{
		return MakeShareable(new FPropertyInterfaceDefaultValueDetails(InDefaultValueView));
	}

	FPropertyInterfaceDefaultValueDetails(TWeakPtr<FPropertyInterfaceDefaultValueView> InDefaultValueView);

	~FPropertyInterfaceDefaultValueDetails();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(class IDetailLayoutBuilder& DetailLayout) override;

	/** If we check the checkbox, we set a metadata on the variable that allows Verse to use the default value for this variable. */
	void OnDefaultValueEditingChanged(bool bCanEdit, TSharedPtr<IPropertyHandle> Handle);

	/** If we allow using the default value for a variable (as specified in the editor), the checkbox next to that variable is checked. */
	bool IsDefaultValueEditingEnabled(TSharedPtr<IPropertyHandle> Handle) const;

private:
	TWeakObjectPtr<UPropertyInterfaceBlueprint> PropertyInterfaceBlueprint;
	TWeakPtr<FPropertyInterfaceDefaultValueView> DefaultValueView;
	IDetailLayoutBuilder* DetailLayoutPtr;
};