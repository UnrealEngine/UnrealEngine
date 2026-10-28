// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "IPropertyTypeCustomization.h"
#include "PropertyEditorModule.h"
#include "Templates/SharedPointer.h"


namespace UE::Subsonic::Editor
{
	// Picks out the FName properties that carry the name type marker (see SubsonicNameTypes.h), the only ones the
	// editor module registers FSubsonicNameCustomization for.
	class FSubsonicNameTypeIdentifier : public IPropertyTypeIdentifier
	{
	public:
		virtual bool IsPropertyTypeCustomized(const IPropertyHandle& PropertyHandle) const override;
	};

	// The Inspector row for an action's name member: the name selector in place of the text box, listing the names
	// of the collection the Event Tree is editing, and renaming a name across the collection for an action of its own
	// events. Outside that Inspector there is no collection to take names from, so the row keeps the default text box.
	class FSubsonicNameCustomization : public IPropertyTypeCustomization
	{
	public:
		static TSharedRef<IPropertyTypeCustomization> MakeInstance();

		// IPropertyTypeCustomization
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;
		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;
	};
} // namespace UE::Subsonic::Editor
