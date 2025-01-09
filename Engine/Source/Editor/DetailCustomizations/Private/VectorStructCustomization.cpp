// Copyright Epic Games, Inc. All Rights Reserved.

#include "Customizations/VectorStructCustomization.h"

#include "HAL/Platform.h"
#include "HAL/PlatformCrt.h"
#include "Misc/AssertionMacros.h"
#include "PropertyHandle.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"

class IPropertyTypeCustomization;

#define LOCTEXT_NAMESPACE "FVectorStructCustomization"

namespace UE::Editor::DetailCustomizations::Private
{
	static TAutoConsoleVariable<bool> ShowVector3Children(
		TEXT("Editor.DetailCustomizations.ShowVector3Children"),
		true,
		TEXT("When true, the detail customizations for Vector3 variants expand to show children")
	);

	static TOptional<bool> UseForwardRightUpDisplayNames;
}

TSharedRef<IPropertyTypeCustomization> FVectorStructCustomization::MakeInstance() 
{
	return MakeShareable(new FVectorStructCustomization);
}

bool FVectorStructCustomization::UseForwardRightUpDisplayNames()
{
	if (!UE::Editor::DetailCustomizations::Private::UseForwardRightUpDisplayNames.IsSet())
	{
		if (IConsoleVariable* UseForwardRightUpDisplayNamesVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("Editor.UseForwardRightUpDisplayNames")))
		{
			UE::Editor::DetailCustomizations::Private::UseForwardRightUpDisplayNames = UseForwardRightUpDisplayNamesVariable->GetBool();
		}
	}
	return UE::Editor::DetailCustomizations::Private::UseForwardRightUpDisplayNames.Get(false/*DefaultValue*/);
}

void FVectorStructCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	if (UE::Editor::DetailCustomizations::Private::ShowVector3Children.GetValueOnGameThread())
	{
		FMathStructCustomization::CustomizeChildren(StructPropertyHandle, StructBuilder, StructCustomizationUtils);
	}
}

void FVectorStructCustomization::GetSortedChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, TArray< TSharedRef<IPropertyHandle> >& OutChildren)
{
	static const FName X("X");
	static const FName Y("Y");
	static const FName Z("Z");

	const bool bUseForwardRightUpDisplayNames = UseForwardRightUpDisplayNames();
	
	TSharedPtr<IPropertyHandle> VectorChildren[3];

	uint32 NumChildren;
	StructPropertyHandle->GetNumChildren(NumChildren);

	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
	{
		TSharedRef<IPropertyHandle> ChildHandle = StructPropertyHandle->GetChildHandle(ChildIndex).ToSharedRef();
		const FName PropertyName = ChildHandle->GetProperty()->GetFName();

		if (PropertyName == X)
		{
			if (bUseForwardRightUpDisplayNames)
			{
				ChildHandle->SetPropertyDisplayName(LOCTEXT("ForwardDisplayName", "Forward (was X)"));
				ChildHandle->SetToolTipText(LOCTEXT("ForwardToolTip", "Forward (was X)"));
			}

			VectorChildren[0] = ChildHandle;
		}
		else if (PropertyName == Y)
		{
			if (bUseForwardRightUpDisplayNames)
			{
				ChildHandle->SetPropertyDisplayName(LOCTEXT("RightDisplayName", "Right (was Y)"));
				ChildHandle->SetToolTipText(LOCTEXT("RightToolTip", "Right (was Y)"));
			}

			VectorChildren[1] = ChildHandle;
		}
		else
		{
			check(PropertyName == Z);

			if (bUseForwardRightUpDisplayNames)
			{
				ChildHandle->SetPropertyDisplayName(LOCTEXT("UpDisplayName", "Up (was Z)"));
				ChildHandle->SetToolTipText(LOCTEXT("UpToolTip", "Up (was Z)"));
			}

			VectorChildren[2] = ChildHandle;
		}
	}

	OutChildren.Add(VectorChildren[0].ToSharedRef());
	OutChildren.Add(VectorChildren[1].ToSharedRef());
	OutChildren.Add(VectorChildren[2].ToSharedRef());
}

#undef LOCTEXT_NAMESPACE
