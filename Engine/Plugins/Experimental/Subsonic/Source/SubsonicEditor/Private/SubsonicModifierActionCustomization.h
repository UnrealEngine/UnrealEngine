// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"

namespace UE::Subsonic::Editor
{
	// Presents a modifier-action shell (a first-class action that embeds a single modifier through a
	// ShowOnlyInnerProperties member) as a flat action in the details panel: the shell's own struct row is
	// suppressed and the embedded modifier's fields render inline, after the action's identifier / config
	// rows, with no struct expander. Registered per concrete shell type by the editor module.
	class FSubsonicModifierActionCustomization : public IPropertyTypeCustomization
	{
	public:
		static TSharedRef<IPropertyTypeCustomization> MakeInstance();

		// IPropertyTypeCustomization
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;
		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;
	};
} // namespace UE::Subsonic::Editor
