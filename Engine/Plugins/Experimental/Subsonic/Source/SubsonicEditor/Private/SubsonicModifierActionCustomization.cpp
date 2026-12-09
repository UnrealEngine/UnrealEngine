// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicModifierActionCustomization.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "PropertyHandle.h"

namespace UE::Subsonic::Editor
{
	TSharedRef<IPropertyTypeCustomization> FSubsonicModifierActionCustomization::MakeInstance()
	{
		return MakeShared<FSubsonicModifierActionCustomization>();
	}

	void FSubsonicModifierActionCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils)
	{
	}

	void FSubsonicModifierActionCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils)
	{
		uint32 NumChildren = 0;
		if (PropertyHandle->GetNumChildren(NumChildren) != FPropertyAccess::Success)
		{
			return;
		}

		TArray<TSharedPtr<IPropertyHandle>> FlattenedModifierHandles;
		for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
		{
			TSharedPtr<IPropertyHandle> ChildHandle = PropertyHandle->GetChildHandle(ChildIndex);
			if (!ChildHandle.IsValid())
			{
				continue;
			}

			const FProperty* ChildProperty = ChildHandle->GetProperty();
			if (ChildProperty && ChildProperty->HasMetaData(TEXT("ShowOnlyInnerProperties")))
			{
				uint32 NumInner = 0;
				if (ChildHandle->GetNumChildren(NumInner) == FPropertyAccess::Success)
				{
					for (uint32 InnerIndex = 0; InnerIndex < NumInner; ++InnerIndex)
					{
						FlattenedModifierHandles.Add(ChildHandle->GetChildHandle(InnerIndex));
					}
				}
				continue;
			}

			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
		}

		for (const TSharedPtr<IPropertyHandle>& InnerHandle : FlattenedModifierHandles)
		{
			if (InnerHandle.IsValid())
			{
				ChildBuilder.AddProperty(InnerHandle.ToSharedRef());
			}
		}
	}
} // namespace UE::Subsonic::Editor
