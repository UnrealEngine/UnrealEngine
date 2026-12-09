// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "UObject/ObjectKey.h"

class SWidget;

namespace verse
{
class skeletal_animation;
}

using FOnSkeletalAnimationClassPicked = TDelegate<void(TSubclassOf<verse::skeletal_animation>)>;

class FSkeletalAnimationCustomization : public IPropertyTypeCustomization
{
public:
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	// Temp: Make a picker to choose a skeletal animation verse subclass
	// This should be removed when SEverythingPicker supports asset thumbnails properly 
	static TSharedRef<SWidget> MakeSkeletalAnimationPicker(FOnSkeletalAnimationClassPicked OnSkeletalAnimationClassPicked);
};
