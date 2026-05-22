// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "UObject/StructOnScope.h"

namespace UE::UAF::Editor
{
	class FControlRigDescCustomization : public IPropertyTypeCustomization
	{
	public:
		FControlRigDescCustomization() = default;
		virtual ~FControlRigDescCustomization();

	private:
		// IPropertyTypeCustomization interface
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

		static TSharedPtr<FStructOnScope> GetControlRigDesc(const TSharedPtr<IPropertyHandle>& StructPropertyHandle);

		void OnObjectsReinstanced(const TMap<UObject*, UObject*>& OldToNewInstanceMap);

		TSharedPtr<IPropertyHandle> StructPropertyHandle;
		TSharedPtr<FStructOnScope> ScopedControlRigDesc;

		FDelegateHandle OnObjectsReinstancedHandle;
	};
}
