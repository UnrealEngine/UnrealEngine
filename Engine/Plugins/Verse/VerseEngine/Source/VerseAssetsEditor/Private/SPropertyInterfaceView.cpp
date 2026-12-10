// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SPropertyInterfaceView.h"
#include "IDetailCustomization.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterfaceDetails.h"
#include "PropertyInterfaceEditor.h"
#include "PropertyEditorModule.h"

#define LOCTEXT_NAMESPACE "PropertyInterfaceView"

void SPropertyInterfaceView::Construct(const FArguments& InArgs, TSharedPtr<FPropertyInterfaceEditor> InBlueprintEditor)
{
	BlueprintEditor = InBlueprintEditor;

	UPropertyInterfaceBlueprint* PropertyInterface = Cast<UPropertyInterfaceBlueprint>(InBlueprintEditor->GetBlueprintObj());

	// Create a property view
	FPropertyEditorModule& EditModule = FModuleManager::Get().GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.bShowOptions = false;
	DetailsViewArgs.ColumnWidth = 0.75f;
	PropertyView = EditModule.CreateDetailView(DetailsViewArgs);
 	TWeakPtr<FPropertyInterfaceEditor> LocalWeakThis = InBlueprintEditor;
 	FOnGetDetailCustomizationInstance LayoutObjectDetails = FOnGetDetailCustomizationInstance::CreateStatic(&UE::PropertyInterface::Private::FPropertyInterfaceDetails::MakeInstance, LocalWeakThis);
 	PropertyView->RegisterInstancedCustomPropertyLayout(UPropertyInterfaceBlueprint::StaticClass(), LayoutObjectDetails);
	PropertyView->SetObject(PropertyInterface);

	//TODOYO: ensure we don't display blueprint info.

	ChildSlot
	[
		PropertyView.ToSharedRef()
	];
}

SPropertyInterfaceView::~SPropertyInterfaceView()
{
}

#undef LOCTEXT_NAMESPACE
