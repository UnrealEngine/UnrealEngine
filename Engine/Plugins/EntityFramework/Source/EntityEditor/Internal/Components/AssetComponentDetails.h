// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IDetailCustomization.h"
//#include "UObject/WeakObjectPtrTemplates.h"
#include "Input/Reply.h"

class IDetailLayoutBuilder;
class IPropertyUtilities;

namespace verse
{
	class component;
}

class FAssetComponentDetails : public IDetailCustomization
{
public:
	ENTITYEDITOR_API static TSharedRef<IDetailCustomization> MakeInstance();
	ENTITYEDITOR_API virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayoutBuilder) override;

private:
	static FReply ReplaceComponent(TWeakObjectPtr<verse::component> TargetComponentWeak, TWeakObjectPtr<UClass> TargetClassWeak, TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak);
};