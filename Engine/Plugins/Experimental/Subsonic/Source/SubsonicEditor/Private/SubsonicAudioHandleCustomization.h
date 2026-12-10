// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"


namespace UE::Subsonic::Editor
{
	// The Inspector row for an action's handle member, registered on every handle type (see SubsonicDataStoreHandle.h) and
	// labeled with the type's DisplayName, such as Generator Source: the handle selector, listing the names of the
	// collection the Event Tree is editing, and renaming a name for an action of its own events. The struct's value is never read, so the row has no children. Outside that Inspector there is no
	// collection to take names from, so the row shows nothing.
	class FSubsonicAudioHandleCustomization : public IPropertyTypeCustomization
	{
	public:
		static TSharedRef<IPropertyTypeCustomization> MakeInstance();

		// IPropertyTypeCustomization
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;
		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;
	};
} // namespace UE::Subsonic::Editor
