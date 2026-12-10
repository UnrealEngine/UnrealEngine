// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DetailCustomizations/NiagaraDataInterfaceDetails.h"
#include "Layout/Visibility.h"
#include "UObject/WeakObjectPtrTemplates.h"

class IDetailLayoutBuilder;
class UNiagaraDataInterfaceArrayFloat2;

/** Adds the optional point canvas to the Vector 2D Array data interface. */
class FNiagaraDataInterfaceArrayFloat2Details : public FNiagaraDataInterfaceDetailsBase
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

private:
	EVisibility GetCanvasVisibility() const;

	TWeakObjectPtr<UNiagaraDataInterfaceArrayFloat2> WeakDataInterface;
};
