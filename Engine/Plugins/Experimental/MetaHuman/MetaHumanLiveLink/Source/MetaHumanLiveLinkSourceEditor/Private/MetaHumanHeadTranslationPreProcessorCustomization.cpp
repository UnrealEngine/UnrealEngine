// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanHeadTranslationPreProcessorCustomization.h"
#include "MetaHumanHeadTranslationPreProcessor.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "IDetailChildrenBuilder.h"

#define LOCTEXT_NAMESPACE "MetaHumanHeadTranslationPreProcessorCustomization"



void FMetaHumanHeadTranslationPreProcessorPropertyCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	// Customise title and place capture button in header
	const TSharedRef<IPropertyHandle> CaptureNeutralHeadTranslationProperty = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(UMetaHumanHeadTranslationPreProcessor, bCaptureNeutralHeadTranslation)).ToSharedRef();
	const FText ButtonLabel = LOCTEXT("CaptureNeutralHeadTranslationButtonLabel", "Capture Neutral Head Translation");

	InHeaderRow.NameContent()[
		SNew(STextBlock)
		.Text(LOCTEXT("HeadTranslationLabel", "MetaHuman Head Translation"))
		.Font(IDetailLayoutBuilder::GetDetailFont())
	]
	.ValueContent()
	[
		SNew(SButton)
		.Text(ButtonLabel)
		.OnClicked_Lambda([CaptureNeutralHeadTranslationProperty]
		{
			CaptureNeutralHeadTranslationProperty->SetValue(true);
			return FReply::Handled();
		})
	];;
}

void FMetaHumanHeadTranslationPreProcessorPropertyCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	if (!InPropertyHandle->IsValidHandle())
	{
		return;
	}
	
	// Add all object properties except bCaptureNeutralFrame, we update that via the button in the header.
	const TSharedRef<IPropertyHandle> NeutralHeadTranslationProperty = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(UMetaHumanHeadTranslationPreProcessor, NeutralHeadTranslation)).ToSharedRef();
	
	InChildBuilder.AddProperty(NeutralHeadTranslationProperty);
}

TSharedRef<IPropertyTypeCustomization> FMetaHumanHeadTranslationPreProcessorPropertyCustomization::MakeInstance()
{
	return MakeShareable(new FMetaHumanHeadTranslationPreProcessorPropertyCustomization);
}

#undef LOCTEXT_NAMESPACE
