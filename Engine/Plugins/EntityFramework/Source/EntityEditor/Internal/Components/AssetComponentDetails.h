// Copyright Epic Games, Inc. All Rights Reserved.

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
	void CustomizeDetailsForBaseAssetComponent(TNotNull<verse::component*> BaseAssetComponent, IDetailLayoutBuilder& DetailLayoutBuilder) const;
	void CustomizeDetailsForChildAssetComponent(TNotNull<verse::component*> ChildAssetComponent, IDetailLayoutBuilder& DetailLayoutBuilder) const;

	static FReply ReplaceComponent(TWeakObjectPtr<verse::component> TargetComponentWeak, TWeakObjectPtr<UClass> TargetClassWeak, TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak);
};