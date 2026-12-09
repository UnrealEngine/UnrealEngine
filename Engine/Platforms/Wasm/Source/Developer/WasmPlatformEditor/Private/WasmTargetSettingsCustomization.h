// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SlateFwd.h"
#include "Misc/Attribute.h"
#include "Input/Reply.h"
#include "IDetailCustomization.h"
#include "TargetPlatformAudioCustomization.h"

#include "Widgets/SCompoundWidget.h"

class IPropertyHandle;
class SEditableTextBox;
class SErrorText;


//////////////////////////////////////////////////////////////////////////
// FWasmTargetSettingsCustomization

class FWasmTargetSettingsCustomization : public IDetailCustomization
{
public:
	~FWasmTargetSettingsCustomization();

	// Makes a new instance of this detail layout class for a specific detail view requesting it
	static TSharedRef<IDetailCustomization> MakeInstance();

	// IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
	// End of IDetailCustomization interface

private:
	FWasmTargetSettingsCustomization();

	void BuildDeprecationMessage(IDetailLayoutBuilder& DetailLayout);
	void BuildEmscriptenCategory(IDetailLayoutBuilder& DetailLayout);

	//Audio plugin widget builder:
	FAudioPluginWidgetManager AudioPluginWidgetManager;
};
