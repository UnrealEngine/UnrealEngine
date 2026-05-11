// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"

namespace UE::Subsonic::Editor
{
	// Details customization for FGeneratorSourceParameterStore.
	// Shows a read-only-structure property bag whose schema is derived from
	// the sound asset.  Parameter values are editable; adding/removing
	// parameters is not (they come from the sound signature).
	class FSubsonicGeneratorSourceParameterStoreCustomization : public IPropertyTypeCustomization
	{
	public:
		static TSharedRef<IPropertyTypeCustomization> MakeInstance();

		// IPropertyTypeCustomization
		virtual void CustomizeHeader(
			TSharedRef<IPropertyHandle> PropertyHandle,
			FDetailWidgetRow& HeaderRow,
			IPropertyTypeCustomizationUtils& Utils) override;

		virtual void CustomizeChildren(
			TSharedRef<IPropertyHandle> PropertyHandle,
			IDetailChildrenBuilder& ChildBuilder,
			IPropertyTypeCustomizationUtils& Utils) override;
	};
} // namespace UE::Subsonic::Editor
