// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVFoliageInfoCustomization.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"
#include "Widgets/Layout/SBox.h"

#include "PCGNode.h"
#include "PCGSettings.h"

#include "DataTypes/PVFoliageInfo.h"

#include "Widgets/Text/STextBlock.h"

TSharedRef<IPropertyTypeCustomization> FPVFoliageInfoCustomization::MakeInstance()
{
	return MakeShareable(new FPVFoliageInfoCustomization());
}

void FPVFoliageInfoCustomization::CustomizeHeader(
	TSharedRef<IPropertyHandle> InPropertyHandle,
	FDetailWidgetRow& HeaderRow,
	IPropertyTypeCustomizationUtils& InCustomizationUtils
)
{
	const TSharedPtr<IPropertyHandle> NameHandle = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPVFoliageInfo, Name));

	// Surfaces the entry name while the row is collapsed, so a long palette can be read without expanding
	// every element.
	HeaderRow
		.NameContent()
		[
			InPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			SNew(STextBlock)
			.Font(InCustomizationUtils.GetRegularFont())
			.Text(TAttribute<FText>::CreateLambda([NameHandle]()
				{
					FName EntryName;

					if (NameHandle.IsValid() && NameHandle->GetValue(EntryName) == FPropertyAccess::Success)
					{
						return FText::FromName(EntryName);
					}

					return FText::GetEmpty();
				}))
		];
}

void FPVFoliageInfoCustomization::CustomizeChildren(
	TSharedRef<IPropertyHandle> InPropertyHandle,
	IDetailChildrenBuilder& ChildBuilder,
	IPropertyTypeCustomizationUtils& InCustomizationUtils
)
{
	TArray<UObject*> OuterObjects;
	InPropertyHandle->GetOuterObjects(OuterObjects);

	// A row edited across several selected nodes at once has no single answer to "is this entry driven by a
	// pin", so those rows are left alone.
	TWeakObjectPtr<const UPCGNode> WeakNode = nullptr;

	if (OuterObjects.Num() == 1)
	{
		if (const UPCGSettings* Settings = Cast<UPCGSettings>(OuterObjects[0]))
		{
			WeakNode = Cast<UPCGNode>(Settings->GetOuter());
		}
	}

	const TSharedPtr<IPropertyHandle> NameHandle = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPVFoliageInfo, Name));

	uint32 NumChild = 0;
	InPropertyHandle->GetNumChildren(NumChild);

	for (uint32 ChildIndex = 0; ChildIndex < NumChild; ++ChildIndex)
	{
		const TSharedPtr<IPropertyHandle> ChildHandle = InPropertyHandle->GetChildHandle(ChildIndex);

		if (!ChildHandle.IsValid())
		{
			continue;
		}

		IDetailPropertyRow& RowBuilder = ChildBuilder.AddProperty(ChildHandle.ToSharedRef());

		const FProperty* ChildProperty = ChildHandle->GetProperty();

		if (!ChildProperty || ChildProperty->GetFName() != GET_MEMBER_NAME_CHECKED(FPVFoliageInfo, Mesh))
		{
			continue;
		}

		TSharedPtr<SWidget> NameWidget, ValueWidget;
		RowBuilder.GetDefaultWidgets(NameWidget, ValueWidget);
		
		RowBuilder.CustomWidget()
		.NameContent()
		[
			NameWidget.ToSharedRef()
		]
		.ValueContent()
		[
			SNew(SBox)
			// Greyed rather than cleared, so unplugging the pin brings back the previously picked mesh.
			.IsEnabled_Lambda([WeakNode, NameHandle]() -> bool
			{
				const UPCGNode* Node = WeakNode.Get();

				FName EntryName;

				if (!Node || !NameHandle.IsValid() || NameHandle->GetValue(EntryName) != FPropertyAccess::Success)
				{
					return true;
				}

				return !Node->IsInputPinConnected(EntryName);
			})
			[
				ValueWidget.ToSharedRef()
			]
		];
	}
}
