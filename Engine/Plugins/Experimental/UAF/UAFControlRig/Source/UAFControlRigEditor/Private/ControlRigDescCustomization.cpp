// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigDescCustomization.h"

#include "AnimNextControlRigModule.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"
#include "UAF/AnimNodes/UAFControlRigNode.h"

#define LOCTEXT_NAMESPACE "ControlRigDescCustomization"

namespace UE::UAF::Editor
{
	FControlRigDescCustomization::~FControlRigDescCustomization()
	{
		if (OnObjectsReinstancedHandle.IsValid())
		{
			ControlRig::FAnimNextControlRigModule::OnObjectsReinstanced.Remove(OnObjectsReinstancedHandle);
		}
	}

	void FControlRigDescCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
	{
		if (TSharedPtr<IPropertyUtilities> PropertyUtils = InCustomizationUtils.GetPropertyUtilities())
		{
			const TArray<TWeakObjectPtr<UObject>>& SelectedObjects = PropertyUtils->GetSelectedObjects();
			if (SelectedObjects.Num() != 1)
			{
				// We don't handle multi-node selection
				return;
			}
		}

		StructPropertyHandle = InPropertyHandle;
		ScopedControlRigDesc = GetControlRigDesc(InPropertyHandle);

		FUAFControlRigDesc* ControlRigDesc = (FUAFControlRigDesc*)ScopedControlRigDesc->GetStructMemory();
		if (ControlRigDesc == nullptr)
		{
			return;
		}

		// If this desc loaded before its ControlRig asset, its cached data is still stale.
		ControlRigDesc->ConditionalRefresh();

		OnObjectsReinstancedHandle = ControlRig::FAnimNextControlRigModule::OnObjectsReinstanced.AddRaw(this, &FControlRigDescCustomization::OnObjectsReinstanced);

		if (TSharedPtr<IPropertyHandle> ControlRigRefHandle = InPropertyHandle->GetChildHandle(FName("ControlRigReference")))
		{
			ControlRigRefHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([this]()
				{
					FUAFControlRigDesc* ControlRigDesc = (FUAFControlRigDesc*)ScopedControlRigDesc->GetStructMemory();
					ControlRigDesc->Refresh();
				}));
		}

		if (TSharedPtr<IPropertyHandle> ControlRigSkeletonHandle = InPropertyHandle->GetChildHandle(FName("Skeleton")))
		{
			ControlRigSkeletonHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([this]()
				{
					FUAFControlRigDesc* ControlRigDesc = (FUAFControlRigDesc*)ScopedControlRigDesc->GetStructMemory();
					ControlRigDesc->Refresh();
				}));
		}

		if (TSharedPtr<IPropertyHandle> InputBindingsHandle = InPropertyHandle->GetChildHandle(FName("InputBindings")))
		{
			//InputBindingsHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([this]()
			InputBindingsHandle->SetOnChildPropertyValueChanged(FSimpleDelegate::CreateLambda([this]()
				{
					FUAFControlRigDesc* ControlRigDesc = (FUAFControlRigDesc*)ScopedControlRigDesc->GetStructMemory();
					ControlRigDesc->Refresh();
				}));
		}

		InHeaderRow
			.NameContent()
		[
			StructPropertyHandle->CreatePropertyNameWidget()
		];
	}

	void FControlRigDescCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils)
	{
		// --- Add struct default members, as they would be without the customization ---
		uint32 NumChildren = 0;
		if (InPropertyHandle->GetNumChildren(NumChildren) == FPropertyAccess::Success)
		{
			for (uint32 Index = 0; Index < NumChildren; ++Index)
			{
				TSharedRef<IPropertyHandle> ChildPropertyHandle = InPropertyHandle->GetChildHandle(Index).ToSharedRef();

				InChildBuilder.AddProperty(ChildPropertyHandle);
			}
		}
	}

	TSharedPtr<FStructOnScope> FControlRigDescCustomization::GetControlRigDesc(const TSharedPtr<IPropertyHandle>& StructPropertyHandle)
	{
		TSharedPtr<FStructOnScope> ControlRigDesc;

		TArray<TSharedPtr<FStructOnScope>> OutStructs;
		StructPropertyHandle->GetOuterStructs(OutStructs);

		if (OutStructs.Num() == 1)
		{
			ControlRigDesc = OutStructs[0];
		}

		return ControlRigDesc;
	}

	void FControlRigDescCustomization::OnObjectsReinstanced(const TMap<UObject*, UObject*>& OldToNewInstanceMap)
	{
		if (ScopedControlRigDesc.IsValid())
		{
			for (const TPair<UObject*, UObject*>& Pair : OldToNewInstanceMap)
			{
				UObject* NewObject = Pair.Value;
				if ((NewObject != nullptr) && NewObject->IsA<UControlRig>())
				{
					FUAFControlRigDesc* ControlRigDesc = (FUAFControlRigDesc*)ScopedControlRigDesc->GetStructMemory();
					ControlRigDesc->Refresh();
					break;
				}
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
