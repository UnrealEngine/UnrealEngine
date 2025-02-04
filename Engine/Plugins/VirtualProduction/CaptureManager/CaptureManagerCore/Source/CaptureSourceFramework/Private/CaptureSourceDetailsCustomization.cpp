// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureSourceDetailsCustomization.h"

#include "CaptureSourceFrameworkModule.h"

#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/SNullWidget.h"

#include "Widgets/SDefaultCaptureSourceCreator.h"
#include "Widgets/SDefaultCaptureSourceCapabilityCreator.h"
#include "Widgets/SDefaultCaptureSourcePropertyCreator.h"
#include "Widgets/SDefaultCaptureSourceCommandCreator.h"

namespace UE::CaptureManager
{

template <typename ... Args>
static FString GenerateKey(Args... InArgs)
{
	static_assert(sizeof...(Args) != 0 && sizeof...(Args) <= 3,
				  "Method currently supports 1 - 3 arguments");

	FString Format;
	if constexpr (sizeof...(Args) == 1)
	{
		Format = TEXT("{0}");
	}
	else if constexpr (sizeof...(Args) == 2)
	{
		Format = TEXT("{0}.{1}");
	}
	else
	{
		Format = TEXT("{0}.{1}.{2}");
	}
	return FString::Format(*Format, { (InArgs)... });
}

FCaptureSourceDetailsCustomization::FCaptureSourceDetailsCustomization()
{
}

void FCaptureSourceDetailsCustomization::RegisterPropertyCustomization(const FString& InCaptureSourceClassId,
																	   const FString& InCapabilityName,
																	   const FString& InPropertyName,
																	   FPropertyWidgetCreator InWidgetCreator)
{
	PropertyCustomizations.Emplace(GenerateKey(InCaptureSourceClassId, InCapabilityName, InPropertyName), MoveTemp(InWidgetCreator));
}

void FCaptureSourceDetailsCustomization::RegisterCommandCustomization(const FString& InCaptureSourceClassId,
																	  const FString& InCapabilityName,
																	  const FString& InCommandName,
																	  FCommandWidgetCreator InWidgetCreator)
{
	CommandCustomizations.Emplace(GenerateKey(InCaptureSourceClassId, InCapabilityName, InCommandName), MoveTemp(InWidgetCreator));
}

void FCaptureSourceDetailsCustomization::RegisterCapabilityCustomization(const FString& InCaptureSourceClassId,
																		 const FString& InCapabilityName,
																		 FCapabilityWidgetCreator InWidgetCreator)
{
	CapabilityCustomizations.Emplace(GenerateKey(InCaptureSourceClassId, InCapabilityName), MoveTemp(InWidgetCreator));
}

void FCaptureSourceDetailsCustomization::RegisterCaptureSourceCustomization(const FString& InCaptureSourceClassId,
																			FCaptureSourceWidgetCreator InWidgetCreator)
{
	CaptureSourceCustomizations.Emplace(GenerateKey(InCaptureSourceClassId), MoveTemp(InWidgetCreator));
}

TSharedPtr<SWidget> FCaptureSourceDetailsCustomization::CreatePropertyWidget(const FString& InCaptureSourceClassId,
																			 FCaptureSourceCapability* InCapability,
																			 const FPropertyDesc& InProperty)
{
	if (!InCapability)
	{
		return SNullWidget::NullWidget;
	}

	FPropertyWidgetCreator* FoundDelegate = PropertyCustomizations.Find(GenerateKey(InCaptureSourceClassId, InCapability->GetName(), InProperty.Name));
	if (FoundDelegate && FoundDelegate->IsBound())
	{
		TSharedPtr<SWidget> Widget = FoundDelegate->Execute(InCaptureSourceClassId, InCapability, InProperty);
		return Widget;
	}

	return SNew(SDefaultCaptureSourcePropertyCreator)
		.Capability(InCapability)
		.Name(InProperty.Name);
}

TSharedPtr<SWidget> FCaptureSourceDetailsCustomization::CreateCommandWidget(const FString& InCaptureSourceClassId,
																			FCaptureSourceCapability* InCapability,
																			const FCommandDesc& InCommand)
{
	if (!InCapability)
	{
		return SNullWidget::NullWidget;
	}

	FCommandWidgetCreator* FoundDelegate = CommandCustomizations.Find(GenerateKey(InCaptureSourceClassId, InCapability->GetName(), InCommand.Name));
	if (FoundDelegate && FoundDelegate->IsBound())
	{
		TSharedPtr<SWidget> Widget = FoundDelegate->Execute(InCaptureSourceClassId, InCapability, InCommand);
		return Widget;
	}

	return SNew(SDefaultCaptureSourceCommandCreator)
		.Capability(InCapability)
		.Name(InCommand.Name);
}

TSharedPtr<SWidget> FCaptureSourceDetailsCustomization::CreateCapabilityWidget(const FString& InCaptureSourceClassId,
																			   FCaptureSourceCapability* InCapability)
{
	if (!InCapability)
	{
		return SNullWidget::NullWidget;
	}

	FCapabilityWidgetCreator* FoundDelegate = CapabilityCustomizations.Find(GenerateKey(InCaptureSourceClassId, InCapability->GetName()));
	if (FoundDelegate && FoundDelegate->IsBound())
	{
		TSharedPtr<SWidget> Widget = FoundDelegate->Execute(InCaptureSourceClassId, InCapability);
		return Widget;
	}

	return SNew(SDefaultCaptureSourceCapabilityCreator)
		.FactoryId(InCaptureSourceClassId)
		.Capability(InCapability);
}

TSharedPtr<SWidget> FCaptureSourceDetailsCustomization::CreateCaptureSourceWidget(const FCaptureSourceDescriptor& InCaptureSourceDescriptor,
																				  FOnCaptureSourceConfigured InCaptureSourceConfigured)
{
	FCaptureSourceWidgetCreator* FoundDelegate = CaptureSourceCustomizations.Find(InCaptureSourceDescriptor.GetId());
	if (FoundDelegate && FoundDelegate->IsBound())
	{
		TSharedPtr<SWidget> Widget = FoundDelegate->Execute(InCaptureSourceDescriptor, MoveTemp(InCaptureSourceConfigured));
		return Widget;
	}

	TSharedPtr<SDefaultCaptureSourceCreator> Widget = SNew(SDefaultCaptureSourceCreator)
		.FactoryId(InCaptureSourceDescriptor.GetId())
		.CreationParams(InCaptureSourceDescriptor.GetCreationParams())
		.OnCaptureSourceConfigured(MoveTemp(InCaptureSourceConfigured));

	return Widget;
}

bool FCaptureSourceDetailsCustomization::ContainsPropertyWidgetCustomization(const FString& InFactoryId,
																			 const FString& InCapabilityName,
																			 const FString& InPropertyName) const
{
	return PropertyCustomizations.Contains(GenerateKey(InFactoryId, InCapabilityName, InPropertyName));
}

bool FCaptureSourceDetailsCustomization::ContainsCommandWidgetCustomization(const FString& InFactoryId,
																			const FString& InCapabilityName,
																			const FString& InCommandName) const
{
	return CommandCustomizations.Contains(GenerateKey(InFactoryId, InCapabilityName, InCommandName));
}

bool FCaptureSourceDetailsCustomization::ContainsCapabilityWidgetCustomization(const FString& InFactoryId,
																			   const FString& InCapabilityName) const
{
	return CapabilityCustomizations.Contains(GenerateKey(InFactoryId, InCapabilityName));
}

bool FCaptureSourceDetailsCustomization::ContainsCaptureSourceWidgetCustomization(const FString& InFactoryId) const
{
	return CaptureSourceCustomizations.Contains(GenerateKey(InFactoryId));
}

}