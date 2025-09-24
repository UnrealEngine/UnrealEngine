// Copyright Epic Games, Inc. All Rights Reserved.

#include "Details/PCGInteractiveToolSettingsDetails.h"

#include "PCGEditorModule.h"
#include "PCGGraph.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "EditorMode/Tools/PCGInteractiveToolSettings.h"

#define LOCTEXT_NAMESPACE "PCGGraphInstanceDetails"

TSharedRef<IDetailCustomization> FPCGInteractiveToolSettingsDetails::MakeInstance()
{
	TSharedRef<FPCGInteractiveToolSettingsDetails> Customization = MakeShared<FPCGInteractiveToolSettingsDetails>();
	Customization->RegisterDelegates();
	return Customization;
}

FPCGInteractiveToolSettingsDetails::FPCGInteractiveToolSettingsDetails()
{
}

FPCGInteractiveToolSettingsDetails::~FPCGInteractiveToolSettingsDetails()
{
	UnregisterDelegates();
}

void FPCGInteractiveToolSettingsDetails::RegisterDelegates()
{
	FCoreUObjectDelegates::OnPostObjectPropertyChanged.AddSP(this, &FPCGInteractiveToolSettingsDetails::Rebuild);
}

void FPCGInteractiveToolSettingsDetails::UnregisterDelegates()
{
	FCoreUObjectDelegates::OnPostObjectPropertyChanged.RemoveAll(this);
}

void FPCGInteractiveToolSettingsDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{	
	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
	DetailBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);

	for(const TWeakObjectPtr<UObject>& Object : ObjectsBeingCustomized)
	{
		UPCGInteractiveToolSettings* InToolSettings = Cast<UPCGInteractiveToolSettings>(Object.Get());
		if(ensure(InToolSettings))
		{
			ToolSettings = InToolSettings;
		}
	}
	
	IDetailCategoryBuilder& CategoryBuilder = DetailBuilder.EditCategory("PCG");
	UPCGGraphInstance* GraphInstance = ToolSettings.IsValid() ? ToolSettings->GetGraphInstance() : nullptr;
	if(GraphInstance != nullptr && GraphInstance->GetUserParametersStruct()->GetNumPropertiesInBag() > 0)
	{
		TArray<TSharedRef<IPropertyHandle>> PropertyHandles;
		CategoryBuilder.GetDefaultProperties(PropertyHandles);
	
		for(TSharedRef<IPropertyHandle> PropertyHandle : PropertyHandles)
		{
			CategoryBuilder.AddProperty(PropertyHandle);

			// We add the parameters right behind the graph property
			if(PropertyHandle->GetProperty()->GetFName() == GET_MEMBER_NAME_CHECKED(UPCGInteractiveToolSettings, ToolGraph))
			{
				IDetailPropertyRow* PropertyRow = CategoryBuilder.AddExternalObjectProperty(
				{GraphInstance}, 
				GET_MEMBER_NAME_CHECKED(UPCGGraphInstance, ParametersOverrides),
				 EPropertyLocation::Default,
				 FAddPropertyParams());
		
				PropertyRow->ShouldAutoExpand(true);
			}
		}		
	}
}

void FPCGInteractiveToolSettingsDetails::CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder)
{
	DetailLayoutBuilder = DetailBuilder;
	IDetailCustomization::CustomizeDetails(DetailBuilder);
}

void FPCGInteractiveToolSettingsDetails::Rebuild(UObject* Object, const FPropertyChangedChainEvent& PropertyChangedChainEvent)
{
	if(Object == ToolSettings)
	{
		if(PropertyChangedChainEvent.Property && PropertyChangedChainEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UPCGInteractiveToolSettings, ToolGraph))
		{
			if(DetailLayoutBuilder.IsValid())
			{
				DetailLayoutBuilder.Pin()->ForceRefreshDetails();
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
