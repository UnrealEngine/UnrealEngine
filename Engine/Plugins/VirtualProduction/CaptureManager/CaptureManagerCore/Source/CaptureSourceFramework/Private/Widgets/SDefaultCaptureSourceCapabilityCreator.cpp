// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SDefaultCaptureSourceCapabilityCreator.h"

#include "Widgets/SDefaultCaptureSourcePropertyCreator.h"
#include "Widgets/SDefaultCaptureSourceCommandCreator.h"

#include "WidgetUtils.h"

#include "CaptureSourceFrameworkModule.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::CaptureManager
{

void SDefaultCaptureSourceCapabilityCreator::Construct(const FArguments& InArgs)
{
	FactoryId = InArgs._FactoryId;
	Capability = InArgs._Capability;

	FCaptureSourceDetailsCustomization& Customization =
		FModuleManager::Get().GetModuleChecked<FCaptureSourceFrameworkModule>("CaptureSourceFramework").GetCustomization();

	TSharedPtr<SVerticalBox> VerticalBox = SNew(SVerticalBox);

	for (const FPropertyDesc& Property : Capability->GetProperties())
	{
		if (Customization.ContainsPropertyWidgetCustomization(FactoryId, Capability->GetName(), Property.Name))
		{
			VerticalBox->AddSlot()
				.AutoHeight()
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					Customization.CreatePropertyWidget(FactoryId, Capability, Property).ToSharedRef()
				];
		}
		else
		{
			FPropertyValue& Value = PropertyValues.Emplace(Property.Name);

			TSharedRef<SDefaultCaptureSourcePropertyCreator> PropertyWidget = SNew(SDefaultCaptureSourcePropertyCreator)
				.Capability(Capability)
				.Name(Property.Name)
				.ValuePtr(&Value);

			VerticalBox->AddSlot()
				.AutoHeight()
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					PropertyWidget
				];
		}
	}

	Capability->SubscribeToEvent(
		FCapturePropertyChangedEvent::EventName,
		FCaptureEventHandler::Type::CreateRaw(this, &SDefaultCaptureSourceCapabilityCreator::HandlePropertyChangedEvent));

	for (const FCommandDesc& Command : Capability->GetCommands())
	{
		TSharedPtr<SVerticalBox> CommandVerticalBox = SNew(SVerticalBox);

		CommandVerticalBox->AddSlot()
			.AutoHeight()
			.VAlign(EVerticalAlignment::VAlign_Center)
			[
				SNew(STextBlock)
					.Text(FText::FromString(Command.Name))
			];

		CommandVerticalBox->AddSlot()
			.AutoHeight()
			.VAlign(EVerticalAlignment::VAlign_Center)
			[
				Customization.CreateCommandWidget(FactoryId, Capability, Command).ToSharedRef()
			];

		VerticalBox->AddSlot()
			.AutoHeight()
			.VAlign(EVerticalAlignment::VAlign_Center)
			[
				CommandVerticalBox.ToSharedRef()
			];
	}

	ChildSlot
		[
			VerticalBox.ToSharedRef()
		];
}

void SDefaultCaptureSourceCapabilityCreator::HandlePropertyChangedEvent(TSharedPtr<const FCaptureEvent> InEvent)
{
	TSharedPtr<const FCapturePropertyChangedEvent> Event = StaticCastSharedPtr<const FCapturePropertyChangedEvent>(InEvent);

	if (!PropertyValues.Contains(Event->Name))
	{
		return;
	}

	PropertyValues[Event->Name] = Event->Value;
}

}