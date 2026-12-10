// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customizations/VectorStructCustomization.h"

#include "Containers/UnrealString.h"
#include "Customizations/VerseLiteralClipboard.h"
#include "DetailWidgetRow.h"
#include "Framework/Commands/UIAction.h"
#include "HAL/Platform.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformCrt.h"
#include "Misc/AssertionMacros.h"
#include "Misc/AxisDisplayInfo.h"
#include "PropertyHandle.h"
#include "UObject/NameTypes.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/UnrealType.h"

class IPropertyTypeCustomization;

namespace UE::Editor::DetailCustomizations::Private
{
	static TAutoConsoleVariable<bool> ShowVector3Children(
		TEXT("Editor.DetailCustomizations.ShowVector3Children"),
		true,
		TEXT("When true, the detail customizations for Vector3 variants expand to show children")
	);
}

TSharedRef<IPropertyTypeCustomization> FVectorStructCustomization::MakeInstance() 
{
	return MakeShareable(new FVectorStructCustomization);
}

void FVectorStructCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	if (UE::Editor::DetailCustomizations::Private::ShowVector3Children.GetValueOnGameThread())
	{
		FMathStructCustomization::CustomizeChildren(StructPropertyHandle, StructBuilder, StructCustomizationUtils);
	}
}

void FVectorStructCustomization::MakeHeaderRow(TSharedRef<IPropertyHandle>& StructPropertyHandle, FDetailWidgetRow& Row)
{
	FMathStructCustomization::MakeHeaderRow(StructPropertyHandle, Row);

	TWeakPtr<IPropertyHandle> PropertyHandleWeak = StructPropertyHandle;
	Row.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FVectorStructCustomization::OnCopy, PropertyHandleWeak)));
	Row.PasteAction(FUIAction(FExecuteAction::CreateSP(this, &FVectorStructCustomization::OnPaste, PropertyHandleWeak)));
}

void FVectorStructCustomization::OnCopy(TWeakPtr<IPropertyHandle> PropertyHandlePtr)
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandlePtr.Pin();
	if (!PropertyHandle.IsValid())
	{
		return;
	}

	FString Value;
	if (PropertyHandle->GetValueAsFormattedString(Value, PPF_Copy) == FPropertyAccess::Success)
	{
		FPlatformApplicationMisc::ClipboardCopy(*Value);
	}
}

void FVectorStructCustomization::OnPaste(TWeakPtr<IPropertyHandle> PropertyHandlePtr)
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandlePtr.Pin();
	if (!PropertyHandle.IsValid())
	{
		return;
	}

	FString PastedText;
	FPlatformApplicationMisc::ClipboardPaste(PastedText);
	if (PastedText.IsEmpty())
	{
		return;
	}

	double Left = 0.0, Up = 0.0, Forward = 0.0;
	if (VerseLiteralClipboard::TryParseVector3(PastedText, Left, Up, Forward))
	{
		const UE::Math::TVector<double> EngineVector = VerseLiteralClipboard::MakeEngineVectorFromLUF<double>(Left, Up, Forward, /*bFlipY=*/true);
		PropertyHandle->SetValueFromFormattedString(FString::Printf(TEXT("(X=%s,Y=%s,Z=%s)"), *LexToString(EngineVector.X), *LexToString(EngineVector.Y), *LexToString(EngineVector.Z)));
	}
	else
	{
		PropertyHandle->SetValueFromFormattedString(PastedText);
	}
}

void FVectorStructCustomization::GetSortedChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, TArray< TSharedRef<IPropertyHandle> >& OutChildren)
{
	static const FName X("X");
	static const FName Y("Y");
	static const FName Z("Z");

	FStructProperty* StructProperty = CastField<FStructProperty>(StructPropertyHandle->GetProperty());
	if (!ensureMsgf(StructProperty, TEXT("Vector customization only supports UScriptStruct.")))
	{
		return;
	}

	constexpr int32 NumberOfElements = 3;
	TSharedPtr<IPropertyHandle> VectorChildren[NumberOfElements];

	uint32 NumChildren;
	StructPropertyHandle->GetNumChildren(NumChildren);

	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
	{
		TSharedRef<IPropertyHandle> ChildHandle = StructPropertyHandle->GetChildHandle(ChildIndex).ToSharedRef();
		const FName PropertyName = ChildHandle->GetProperty()->GetFName();

		if (PropertyName == X)
		{
			ChildHandle->SetPropertyDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::X));
			ChildHandle->SetToolTipText(AxisDisplayInfo::GetAxisDisplayName(EAxisList::X));

			VectorChildren[0] = ChildHandle;
		}
		else if (PropertyName == Y)
		{
			ChildHandle->SetPropertyDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Y));
			ChildHandle->SetToolTipText(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Y));

			VectorChildren[1] = ChildHandle;
		}
		else if(PropertyName == Z)
		{
			ChildHandle->SetPropertyDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Z));
			ChildHandle->SetToolTipText(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Z));

			VectorChildren[2] = ChildHandle;
		}
		else
		{
			ensureMsgf(false, TEXT("The property doesn't exist. Vector customization supports X,Y,Z properties. %s"), *StructProperty->Struct->GetFullName());
		}
	}

	for (int32 Index = 0; Index < NumberOfElements; ++Index)
	{
		if (ensureMsgf(VectorChildren[Index], TEXT("Missing a property. Vector customization supports X,Y,Z properties. %s"), *StructProperty->Struct->GetFullName()))
		{
			OutChildren.Add(VectorChildren[Index].ToSharedRef());
		}
	}
}
