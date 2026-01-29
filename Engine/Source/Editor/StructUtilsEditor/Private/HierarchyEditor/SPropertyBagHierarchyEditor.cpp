// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPropertyBagHierarchyEditor.h"
#include "PropertyBagDetails.h"
#include "HierarchyEditor/PropertyBagHierarchyViewModel.h"
#include "PropertyPath.h"
#include "SlateOptMacros.h"
#include "StructUtilsEditorUtilsPrivate.h"
#include "StructUtilsMetadata.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/SDataHierarchyEditor.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Editor.h"

#define LOCTEXT_NAMESPACE "PropertyBagHierarchyEditor"

void SPropertyBagHierarchyEditor::Construct(const FArguments& InArgs, TSharedRef<IPropertyHandle> InPropertyBagHandle, TSharedRef<IPropertyUtilities> InPropertyUtilities)
{
	OnCloseRequested = InArgs._OnCloseRequested;
	
	PropertyBagSchemaCDO = UE::StructUtils::ExtractPropertyBagSchemaCDO(InPropertyBagHandle);
	HierarchyRoot = UE::StructUtils::ExtractHierarchyRoot(InPropertyBagHandle);
	
	if (!PropertyBagSchemaCDO.IsValid() || !HierarchyRoot.IsValid())
	{
		return;
	}
	
	TArray<UObject*> OutOuterObjects;
	InPropertyBagHandle->GetOuterObjects(OutOuterObjects);
	Algo::Transform(OutOuterObjects, OuterObjects, [](UObject* Object)
	{
		return TWeakObjectPtr<UObject>(Object);
	});
	
	HierarchyViewModel.Reset(NewObject<UPropertyBagHierarchyViewModel>(GetTransientPackage()));
	HierarchyViewModel->Initialize(InPropertyBagHandle, InPropertyUtilities);
	
	if (GEditor)
	{
		if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			AssetEditorSubsystem->OnAssetClosedInEditor().AddSP(this, &SPropertyBagHierarchyEditor::OnAssetEditorClosed);
		}
	}
	
	ChildSlot
	[
		SNew(SDataHierarchyEditor, HierarchyViewModel.Get())
		.OnGenerateRowContentWidget(this, &SPropertyBagHierarchyEditor::OnGenerateRowContentWidget)
	]; 
}

void SPropertyBagHierarchyEditor::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	if (!HierarchyViewModel.IsValid())
	{
		return;
	}
	
	uint64 CurrentHash = UE::StructUtils::CalcPropertyDescArrayHash(HierarchyViewModel->GetPropertyDescs());
	if (LastPropertyBagHash != CurrentHash)
	{
		HierarchyViewModel->AddMissingPropertiesToRoot(false);
		HierarchyViewModel->RequestFullRefreshNextFrame();
		LastPropertyBagHash = CurrentHash;
	}
}

TSharedPtr<IPropertyHandle> SPropertyBagHierarchyEditor::GetPropertyBagHandle() const
{ 
	if (HierarchyViewModel.IsValid())
	{
		return HierarchyViewModel->GetPropertyBagHandle(); 
	}
	
	return nullptr;
}

SPropertyBagHierarchyEditor::~SPropertyBagHierarchyEditor()
{
	if (GEditor)
	{
		if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			AssetEditorSubsystem->OnAssetClosedInEditor().RemoveAll(this);
		}
	}
	
	if (HierarchyViewModel.IsValid())
	{
		HierarchyViewModel->Finalize();
		HierarchyViewModel->ConditionalBeginDestroy();
		HierarchyViewModel.Reset();
	}
}

void SPropertyBagHierarchyEditor::NavigateToProperty(const FPropertyBagPropertyDesc& PropertyDesc, bool bAddIfNotFound)
{
	if (!HierarchyViewModel.IsValid())
	{
		return;
	}
	
	FHierarchyElementIdentity Identity = UPropertyBagHierarchyProperty::ConstructIdentity(PropertyDesc);
	TSharedPtr<FHierarchyElementViewModel> FoundViewModel = HierarchyViewModel->GetHierarchyRootViewModel()->FindViewModelForChild(Identity, true);
	
	if (!FoundViewModel.IsValid())
	{
		if (bAddIfNotFound)
		{			
			UHierarchyElement* Root = HierarchyViewModel->GetHierarchyRootViewModel()->GetDataMutable();
			TSubclassOf<UPropertyBagHierarchyProperty> HierarchyPropertyType = PropertyBagSchemaCDO->GetHierarchyPropertyType(PropertyDesc);
			
			if (HierarchyPropertyType)
			{
				UPropertyBagHierarchyProperty* NewHierarchyProperty = NewObject<UPropertyBagHierarchyProperty>(Root, HierarchyPropertyType);
				NewHierarchyProperty->Initialize(PropertyDesc);
				Root->GetChildrenMutable().Add(NewHierarchyProperty);
				HierarchyViewModel->GetHierarchyRootViewModel()->SyncViewModelsToData();
				FoundViewModel = HierarchyViewModel->GetHierarchyRootViewModel()->FindViewModelForChild(Identity, false);
				
				HierarchyViewModel->SetActiveHierarchySection(nullptr);
				
				HierarchyViewModel->RebuildDetails();
				
				FNotificationInfo Info(FText::FormatOrdered(LOCTEXT("MissingHierarchyPropertyAdded", "Property {0} was added to the hierarchy so it can be edited."), 
					FText::FromName(PropertyDesc.Name)));
				
				FSlateNotificationManager::Get().AddNotification(Info);
			}
		}
	}
	
	// We delay navigation by a short duration; the window containing the hierarchy editor might have been added this same frame
	// in which case the navigation would fail. 0.25 seems like a good magic number
	RegisterActiveTimer(0.25f, FWidgetActiveTimerDelegate::CreateLambda([this, Identity](double InCurrentTime, float InDeltaTime)
	{
		HierarchyViewModel->NavigateToElementInHierarchy(HierarchyViewModel->GetHierarchyRootViewModel()->FindViewModelForChild(Identity, true).ToSharedRef());
			
		return EActiveTimerReturnType::Stop;
	}));	
}

TSharedRef<SWidget> SPropertyBagHierarchyEditor::OnGenerateRowContentWidget(TSharedRef<FHierarchyElementViewModel> ElementViewModel) const
{
	if (ElementViewModel->GetDataMutable()->IsA<UPropertyBagHierarchyProperty>())
	{
		TSharedRef<FPropertyBagHierarchyPropertyViewModel> HierarchyPropertyViewModel = StaticCastSharedRef<FPropertyBagHierarchyPropertyViewModel>(ElementViewModel);
				
		const FPropertyBagPropertyDesc* Desc = HierarchyPropertyViewModel->GetPropertyDesc();
		FEdGraphPinType PinType = Desc ? UE::StructUtils::GetPropertyDescAsPin(*Desc) : FEdGraphPinType();
		
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f)
			[
				SNew(SImage)
				.Image(FBlueprintEditorUtils::GetIconFromPin(PinType))
				.ColorAndOpacity(PropertyBagSchemaCDO->GetPinTypeColor(PinType))
			]
			+ SHorizontalBox::Slot()
			[
				SNew(SHierarchyElement, HierarchyPropertyViewModel)
			];
	}
	
	if(ElementViewModel->GetDataMutable()->IsA<UPropertyBagHierarchyCategory>())
	{
		TSharedRef<FHierarchyCategoryViewModel> HierarchyCategoryViewModel = StaticCastSharedRef<FHierarchyCategoryViewModel>(ElementViewModel);
		return SNew(SHierarchyElement, HierarchyCategoryViewModel)
			.Style(&FDataHierarchyEditorStyle::Get().GetWidgetStyle<FInlineEditableTextBlockStyle>("HierarchyEditor.Category"));
	}
			
	return SNew(STextBlock).Text(ElementViewModel->ToStringAsText());
}

void SPropertyBagHierarchyEditor::OnAssetEditorClosed(UObject* Object, IAssetEditorInstance* AssetEditorInstance) const
{
	if (OuterObjects.Contains(Object))
	{
		OnCloseRequested.ExecuteIfBound();
	}
}

#undef LOCTEXT_NAMESPACE
