// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSourceCapability.h"
#include "CaptureSourceFactory.h"

#include "Widgets/SWidget.h"

#include "Widgets/SDefaultCaptureSourceCreator.h"

namespace UE::CaptureManager
{

class CAPTURESOURCEFRAMEWORK_API FCaptureSourceDetailsCustomization
{
public:

	DECLARE_DELEGATE_RetVal_ThreeParams(TSharedPtr<SWidget>, FPropertyWidgetCreator, const FString&, FCaptureSourceCapability*, const FPropertyDesc&);
	DECLARE_DELEGATE_RetVal_ThreeParams(TSharedPtr<SWidget>, FCommandWidgetCreator, const FString&, FCaptureSourceCapability*, const FCommandDesc&);
	DECLARE_DELEGATE_RetVal_TwoParams(TSharedPtr<SWidget>, FCapabilityWidgetCreator, const FString&, FCaptureSourceCapability*);
	DECLARE_DELEGATE_RetVal_TwoParams(TSharedPtr<SWidget>, FCaptureSourceWidgetCreator, const FCaptureSourceDescriptor&, FOnCaptureSourceConfigured);

	FCaptureSourceDetailsCustomization();

	void RegisterPropertyCustomization(const FString& InCaptureSourceClassId,
									   const FString& InCapabilityName,
									   const FString& InPropertyName,
									   FPropertyWidgetCreator InWidgetCreator);

	void RegisterCommandCustomization(const FString& InCaptureSourceClassId,
									  const FString& InCapabilityName,
									  const FString& InCommandName,
									  FCommandWidgetCreator InWidgetCreator);

	void RegisterCapabilityCustomization(const FString& InCaptureSourceClassId,
										 const FString& InCapabilityName,
										 FCapabilityWidgetCreator InWidgetCreator);

	void RegisterCaptureSourceCustomization(const FString& InCaptureSourceClassId,
											FCaptureSourceWidgetCreator InWidgetCreator);

	TSharedPtr<SWidget> CreatePropertyWidget(const FString& InCaptureSourceClassId,
											 FCaptureSourceCapability* InCapability,
											 const FPropertyDesc& InProperty);

	TSharedPtr<SWidget> CreateCommandWidget(const FString& InCaptureSourceClassId,
											FCaptureSourceCapability* InCapability,
											const FCommandDesc& InCommand);

	TSharedPtr<SWidget> CreateCapabilityWidget(const FString& InCaptureSourceClassId,
											   FCaptureSourceCapability* InCapability);

	TSharedPtr<SWidget> CreateCaptureSourceWidget(const FCaptureSourceDescriptor& InCaptureSourceDescriptor,
												  FOnCaptureSourceConfigured InCaptureSourceCreated);

	bool ContainsPropertyWidgetCustomization(const FString& InFactoryId,
											 const FString& InCapabilityName,
											 const FString& InPropertyName) const;

	bool ContainsCommandWidgetCustomization(const FString& InFactoryId,
											const FString& InCapabilityName,
											const FString& InCommandName) const;

	bool ContainsCapabilityWidgetCustomization(const FString& InFactoryId,
											   const FString& InCapabilityName) const;

	bool ContainsCaptureSourceWidgetCustomization(const FString& InFactoryId) const;

private:

	TMap<FString, FPropertyWidgetCreator> PropertyCustomizations;
	TMap<FString, FCommandWidgetCreator> CommandCustomizations;
	TMap<FString, FCaptureSourceWidgetCreator> CaptureSourceCustomizations;
	TMap<FString, FCapabilityWidgetCreator> CapabilityCustomizations;
};

}