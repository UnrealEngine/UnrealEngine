// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigShapeSettingsDetails.h"
#include "Widgets/SWidget.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"
#include "IPythonScriptPlugin.h"
#include "RigVMPythonUtils.h"
#include "Editor/ControlRigWrapperObject.h"
#include "Units/Execution/RigUnit_DynamicHierarchy.h"
#include "Widgets/SRigVMGraphPinNameListValueWidget.h"
#include "ControlRig.h"
#include "ControlRigAsset.h"
#include "ControlRigShapeNameList.h"

#define LOCTEXT_NAMESPACE "ControlRigCompilerDetails"

namespace UE::ControlRigEditor
{

FControlRigShapeSettingsDetails::FControlRigShapeSettingsDetails()
	: ControlRigShapeNameList(MakeShared<FControlRigShapeNameList>())
{
}

void FControlRigShapeSettingsDetails::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InStructCustomizationUtils)
{
	TArray<UObject*> Objects;
	InStructPropertyHandle->GetOuterObjects(Objects);
	
	// This block is in here to ensure we are only showing the modifier details in the blueprint editor
	if (Objects.Num() == 1)
	{
		for (UObject* Object : Objects)
		{
			if (Object->IsA<UControlRigWrapperObject>())
			{
				// Note that multi selection of rigs is not currently supported (each rig has to show a different name list)
				ControlRigWrapperObject = Cast<UControlRigWrapperObject>(Object);
				break;
			}
		}
	}

	InHeaderRow.NameContent()
		[
			InStructPropertyHandle->CreatePropertyNameWidget()
		];	
}

void FControlRigShapeSettingsDetails::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& InStructBuilder, IPropertyTypeCustomizationUtils& InStructCustomizationUtils)
{
	if (InStructPropertyHandle->IsValidHandle() && ControlRigWrapperObject != nullptr)
	{
		if (UControlRig* ControlRig = GetControlRig(ControlRigWrapperObject))
		{
			ControlRigShapeNameList->GenerateShapeLibraryList(ControlRig);

			uint32 NumChildren = 0;
			if (InStructPropertyHandle->GetNumChildren(NumChildren) == FPropertyAccess::Success)
			{
				TSharedPtr<IPropertyHandle> ShapeSettingsNameProperty = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FRigUnit_HierarchyAddControl_ShapeSettings, Name));
				if (!ShapeSettingsNameProperty.IsValid())
				{
					return;
				}

				for (uint32 Index = 0; Index < NumChildren; ++Index)
				{
					bool bDefaultContent = true;

					TSharedRef<IPropertyHandle> ChildPropertyHandle = InStructPropertyHandle->GetChildHandle(Index).ToSharedRef();
					if (ChildPropertyHandle->IsSamePropertyNode(ShapeSettingsNameProperty))
					{
						ControlRigShapeNameList->CreateShapeLibraryListWidget(InStructBuilder, ShapeSettingsNameProperty);
						bDefaultContent = false;
					}

					if (bDefaultContent)
					{
						InStructBuilder.AddProperty(ChildPropertyHandle);
					}
				}
			}
		}
	}
}

UControlRig* FControlRigShapeSettingsDetails::GetControlRig(UControlRigWrapperObject* InControlRigWrapperObject)
{
	if (URigVMUnitNode* UnitNode = Cast<URigVMUnitNode>(InControlRigWrapperObject->GetSubject()))
	{
		FControlRigAssetInterfacePtr AssetInterface = IControlRigAssetInterface::GetInterfaceOuter(UnitNode);
		if (AssetInterface)
		{
			if (UControlRig* ControlRig = AssetInterface->GetDebuggedControlRig())
			{
				return ControlRig;
			}
		}
	}

	return nullptr;
}

} // end namespace UE::ControlRigEditor

#undef LOCTEXT_NAMESPACE
