// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterfaceLayout.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterfaceDetails.h"
#include "PropertyInterfaceFieldLayout.h"
#include "ScopedTransaction.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "PropertyInterfaceLayout"

namespace UE::PropertyInterface::Private
{

FPropertyInterfaceLayout::FPropertyInterfaceLayout(TWeakPtr<class FPropertyInterfaceDetails> InPropertyInterfaceDetails)
		: PropertyInterfaceDetails(InPropertyInterfaceDetails)
{
}

void FPropertyInterfaceLayout::OnChanged()
{
	OnRegenerateChildren.ExecuteIfBound();
}

FText FPropertyInterfaceLayout::OnGetDocumentationText() const
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		if (UPropertyInterfaceBlueprint* PropertyInterface = PropertyInterfaceDetailsSP->GetPropertyInterface())
		{
			return FText::FromString(PropertyInterface->BlueprintDescription);
		}
	}
	return FText();
}

void FPropertyInterfaceLayout::OnDocumentationCommitted(const FText& NewText, ETextCommit::Type InTextCommit)
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		if (UPropertyInterfaceBlueprint* PropertyInterface = PropertyInterfaceDetailsSP->GetPropertyInterface())
		{
			const FString NewDescription = NewText.ToString();
			if (PropertyInterface->BlueprintDescription != NewDescription)
			{
				const FScopedTransaction Transaction(LOCTEXT("ChangeDoc", "Change Property Interface Documentation"));
				PropertyInterface->Modify();

				PropertyInterface->BlueprintDescription = NewDescription;
				PropertyInterface->PostEditChange();
			}
		}
	}
}

void FPropertyInterfaceLayout::SetOnRebuildChildren(FSimpleDelegate InOnRegenerateChildren)
{
	OnRegenerateChildren = InOnRegenerateChildren;
}

void FPropertyInterfaceLayout::GenerateChildContent(IDetailChildrenBuilder& ChildrenBuilder)
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		if (UPropertyInterfaceBlueprint* Struct = PropertyInterfaceDetailsSP->GetPropertyInterface())
		{
			for (const FBPVariableDescription& Variable : Struct->NewVariables)
			{
				TSharedRef<class FPropertyInterfaceFieldLayout> VarLayout = MakeShareable(new FPropertyInterfaceFieldLayout(PropertyInterfaceDetails, SharedThis(this), Variable.VarName));
				ChildrenBuilder.AddCustomBuilder(VarLayout);
			}
		}
	}

	const FText DescriptionToolTip = LOCTEXT("DescriptionToolTip", "An optional description for this Property Interface. This will appear in both UMG and the Verse asset digest.");

	ChildrenBuilder.AddCustomRow(FText::GetEmpty())
		.NameContent()
		[
			SNew(STextBlock)
				.Text(LOCTEXT("Description", "Description"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.ToolTipText(DescriptionToolTip)
		]
		.ValueContent()
		.MinDesiredWidth(300.0f)
		[
			SNew(SEditableTextBox)
				.Text(this, &FPropertyInterfaceLayout::OnGetDocumentationText)
				.OnTextCommitted(this, &FPropertyInterfaceLayout::OnDocumentationCommitted)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.ToolTipText(DescriptionToolTip)
		];
}

FName FPropertyInterfaceLayout::GetName() const
{
/* TODOYO
		auto PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin();
		if (PropertyInterfaceDetailsSP.IsValid())
		{
			if (auto Struct = PropertyInterfaceDetailsSP->GetUserDefinedStruct())
			{
				return Struct->GetFName();
			}
		}
*/
	return NAME_None;
}

}
#undef LOCTEXT_NAMESPACE