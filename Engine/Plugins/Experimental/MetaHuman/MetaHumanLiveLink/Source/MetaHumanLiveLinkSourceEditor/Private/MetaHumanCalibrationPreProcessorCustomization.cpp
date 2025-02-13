// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationPreProcessorCustomization.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "IDetailChildrenBuilder.h"

#include "MetaHumanCalibrationPreProcessor.h"

#define LOCTEXT_NAMESPACE "MetaHumanCalibrationPreProcessorCustomization"

void FMetaHumanCalibrationPreProcessorPropertyCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	// Customise title and place capture button in header
	const TSharedRef<IPropertyHandle> CaptureNeutralFrameProperty = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(UMetaHumanCalibrationPreProcessor, bCaptureNeutralFrame)).ToSharedRef();
	const FText ButtonLabel = LOCTEXT("CaptureNeutralFrameButtonLabel", "Capture Neutral Frame");

	InHeaderRow.NameContent()[
		SNew(STextBlock)
		.Text(LOCTEXT("CalibrationLabel", "MetaHuman Calibration"))
		.Font(IDetailLayoutBuilder::GetDetailFont())
	]
	.ValueContent()
	[
		SNew(SButton)
		.Text(ButtonLabel)
		.OnClicked_Lambda([CaptureNeutralFrameProperty]
		{
			CaptureNeutralFrameProperty->SetValue(true);
			return FReply::Handled();
		})
	];;
}

void FMetaHumanCalibrationPreProcessorPropertyCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	if (!InPropertyHandle->IsValidHandle())
	{
		return;
	}
	
	// Add all object properties except bCaptureNeutralFrame, we update that via the button in the header.
	const TSharedRef<IPropertyHandle> AlphaProperty = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(UMetaHumanCalibrationPreProcessor, Alpha)).ToSharedRef();
	const TSharedRef<IPropertyHandle> NeutralFrameProperty = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(UMetaHumanCalibrationPreProcessor, NeutralFrame)).ToSharedRef();
	const TSharedRef<IPropertyHandle> PropertiesProperty = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(UMetaHumanCalibrationPreProcessor, Properties)).ToSharedRef();
	
	InChildBuilder.AddProperty(AlphaProperty);
	InChildBuilder.AddProperty(NeutralFrameProperty);
	InChildBuilder.AddProperty(PropertiesProperty);
}

TSharedRef<IPropertyTypeCustomization> FMetaHumanCalibrationPreProcessorPropertyCustomization::MakeInstance()
{
	return MakeShareable(new FMetaHumanCalibrationPreProcessorPropertyCustomization);
}

#undef LOCTEXT_NAMESPACE
