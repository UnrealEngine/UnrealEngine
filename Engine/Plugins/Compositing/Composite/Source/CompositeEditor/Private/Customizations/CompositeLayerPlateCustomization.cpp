// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeLayerPlateCustomization.h"

#include "CompositeActor.h"
#include "CompositeCoreSettings.h"
#include "CompositeEditorStyle.h"
#include "CompositeMeshActor.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "Engine/Texture2D.h"
#include "IDetailGroup.h"
#include "IPropertyUtilities.h"
#include "LevelEditorSubsystem.h"
#include "MediaSource.h"
#include "MediaTexture.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "UnrealEdGlobals.h"
#include "Camera/CameraComponent.h"
#include "Editor/UnrealEdEngine.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Layers/CompositeLayerPlate.h"
#include "Profile/IMediaProfileManager.h"
#include "Profile/MediaProfile.h"
#include "Profile/MediaProfilePlaybackManager.h"
#include "Styling/SlateIconFinder.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UI/CompositePlatePassListOwner.h"
#include "UI/SCompositeActorPickerTable.h"
#include "UI/SCompositePassTreePanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"

#define LOCTEXT_NAMESPACE "FCompositeLayerPlateCustomization"

namespace CompositeLayerPlateCustomization
{
	DECLARE_DELEGATE_TwoParams(FOnCustomizePropertyRow, const TSharedPtr<IPropertyHandle>&, IDetailPropertyRow&);
	
	static FName CompositeMeshListColumn_Components = "Components";
}

TSharedRef<IDetailCustomization> FCompositeLayerPlateCustomization::MakeInstance()
{
	return MakeShared<FCompositeLayerPlateCustomization>();
}

void FCompositeLayerPlateCustomization::CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder)
{
	CachedDetailBuilder = DetailBuilder;
	IDetailCustomization::CustomizeDetails(DetailBuilder);
}

void FCompositeLayerPlateCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	TArray<TWeakObjectPtr<UCompositeLayerPlate>> Objects = DetailLayout.GetObjectsOfTypeBeingCustomized<UCompositeLayerPlate>();

	static TArray<FName> HiddenProperties =
	{
		GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, CompositeMeshes),
		GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, MediaPasses),
		GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, LayerPasses)
	};

	for (const FName& PropertyName : HiddenProperties)
	{
		DetailLayout.HideProperty(PropertyName);
	}
	
	IDetailCategoryBuilder& PlateCategory = DetailLayout.EditCategory("Composite", UCompositeLayerPlate::StaticClass()->GetDisplayNameText());

	TMap<FName, CompositeLayerPlateCustomization::FOnCustomizePropertyRow> PropertyCustomizations =
	{
		{
			GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, Texture),
			CompositeLayerPlateCustomization::FOnCustomizePropertyRow::CreateSP(this, &FCompositeLayerPlateCustomization::CustomizeTexturePropertyRow)
		}
	};
	
	// Add all default simple properties ahead of the custom group
	TArray<TSharedRef<IPropertyHandle>> PlateProperties;
	PlateCategory.GetDefaultProperties(PlateProperties, /* bSimpleProperties */ true, /* bAdvancedProperties */ false);
	for (const TSharedRef<IPropertyHandle>& Property : PlateProperties)
	{
		if (!HiddenProperties.Contains(Property->GetProperty()->GetNameCPP()))
		{
			const FName PropertyName = Property->GetProperty()->GetFName();
			IDetailPropertyRow& PropertyRow = PlateCategory.AddProperty(Property);
			if (PropertyCustomizations.Contains(PropertyName))
			{
				PropertyCustomizations[PropertyName].ExecuteIfBound(Property, PropertyRow);
			}
		}
	}
	
	if (Objects.Num() == 1 && Objects[0].IsValid())
	{
		UCompositeLayerPlate* Plate = Cast<UCompositeLayerPlate>(Objects[0].Get());

		IDetailGroup& ActorListGroup = PlateCategory.AddGroup("CompositeMeshContent", LOCTEXT("CompositeMeshGroupName", "Composite Mesh Content"), false, true);
		FCompositeActorPickerListRef ActorListRef(Plate, GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, CompositeMeshes), &Plate->CompositeMeshes);
		
		ActorListGroup.SetToolTip(ActorListRef.GetToolTipText());
		ActorListGroup.AddWidgetRow()
		.WholeRowContent()
		[
			SAssignNew(CompositeMeshPicker, SCompositeActorPickerTable, ActorListRef)
			.SceneOutlinerFilters_Lambda([]()
			{
				constexpr bool bExcludeCompositeMeshActors = false;
				return SCompositeActorPickerTable::MakeDefaultSceneOutlinerFilters(bExcludeCompositeMeshActors);
			})
			.OnGenerateHeaderColumns_Lambda([](TSharedRef<SHeaderRow> InHeaderRow)
			{
				InHeaderRow->AddColumn(
				SHeaderRow::Column(CompositeLayerPlateCustomization::CompositeMeshListColumn_Components)
				.DefaultLabel(LOCTEXT("ComponentsColumnLabel", "Components"))
				.FillWidth(0.4));
			})
			.OnGenerateColumnWidget(this, &FCompositeLayerPlateCustomization::GetCompositeMeshColumnWidget)
			.OnExtendAddMenu(this, &FCompositeLayerPlateCustomization::OnExtendCompositeMeshAddMenu)
			.OnExtendContextMenu(this, &FCompositeLayerPlateCustomization::OnExtendCompositeMeshContextMenu)
			.OnLayoutSizeChanged(this, &FCompositeLayerPlateCustomization::OnLayoutSizeChanged)
			.ShowApplyMaterialSection(true)
			.OnApplyMaterialToActor(this, &FCompositeLayerPlateCustomization::ApplyMaterialToActor)
		];
		
		IDetailGroup& PassesGroup = PlateCategory.AddGroup("Passes", LOCTEXT("PassesGroupName", "Passes"), false, true);

		PassesGroup.AddWidgetRow()
		.WholeRowContent()
		[
			SAssignNew(PassPanel, SCompositePassTreePanel, MakeShared<FCompositePlatePassListOwner>(Plate))
			.OnLayoutSizeChanged(this, &FCompositeLayerPlateCustomization::OnLayoutSizeChanged)
		];
	}  
	else
	{
		// Can't display plate pass panel if multiple plates are selected, so simply put a "Multiple Values" entry in the property list
		PlateCategory.AddCustomRow(LOCTEXT("PassesGroupName", "Passes"))
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("PassesGroupName", "Passes"))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
		.ValueContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("MultipleValues", "Multiple Values"))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		];
	}
}

bool FCompositeLayerPlateCustomization::IsCustomizingObject(UObject* InObject) const
{
	if (TSharedPtr<IDetailLayoutBuilder> Builder = CachedDetailBuilder.Pin())
	{
		TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
		Builder->GetObjectsBeingCustomized(ObjectsBeingCustomized);

		return ObjectsBeingCustomized.Contains(InObject);
	}

	return false;
}

TSharedPtr<SCompositePassTreePanel> FCompositeLayerPlateCustomization::GetPassPanelWidget() const
{
	return PassPanel.Pin();
}

TSharedPtr<SCompositeActorPickerTable> FCompositeLayerPlateCustomization::GetCompositeMeshPickerWidget() const
{
	return CompositeMeshPicker.Pin();
}

void FCompositeLayerPlateCustomization::CustomizeTexturePropertyRow(const TSharedPtr<IPropertyHandle>& InPropertyHandle, IDetailPropertyRow& InPropertyRow)
{
	TexturePropertyHandle = InPropertyHandle;

	InPropertyRow.CustomWidget()
	.NameContent()
	[
		InPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SNew(SObjectPropertyEntryBox)
		.PropertyHandle(InPropertyHandle)
		.AllowedClass(UTexture::StaticClass())
		.AllowCreate(true)
		.ThumbnailPool(CachedDetailBuilder.IsValid() ? CachedDetailBuilder.Pin()->GetThumbnailPool() : nullptr)
		.OnShouldFilterAsset_Lambda([](FAssetData const& AssetData)
		{
			if (UClass* AssetClass = AssetData.GetClass())
			{
				return !(AssetClass->IsChildOf(UTexture2D::StaticClass()) || AssetClass->IsChildOf(UMediaTexture::StaticClass()));
			}

			return true;
		})
		.CustomContentSlot()
		[
			SNew(SHorizontalBox)

			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SComboButton)
				.HasDownArrow(true)
				.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
				.ToolTipText(LOCTEXT("MediaProfileSourceSelectorToolTip", "Select media texture from a media source in the active Media Profile"))
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.OnGetMenuContent(this, &FCompositeLayerPlateCustomization::GetMediaProfileSourceSelectorMenu)
				.IsEnabled(this, &FCompositeLayerPlateCustomization::HasActiveMediaProfile)
				.ButtonContent()
				[
					SNew(SImage)
					.Image(FCompositeEditorStyle::Get().GetBrush("CompositeEditor.MediaProfile"))
				]
			]
		]
	];
}

bool FCompositeLayerPlateCustomization::HasActiveMediaProfile() const
{
	UMediaProfile* ActiveMediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile();
	return IsValid(ActiveMediaProfile);
}

TSharedRef<SWidget> FCompositeLayerPlateCustomization::GetMediaProfileSourceSelectorMenu()
{
	UMediaProfile* ActiveMediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile();
	if (!ActiveMediaProfile)
	{
		return SNullWidget::NullWidget;
	}
	
	const bool bCloseAfterSelection = true;
	FMenuBuilder MenuBuilder(bCloseAfterSelection, nullptr);

	MenuBuilder.BeginSection(NAME_None, LOCTEXT("MediaProfileSourcesSectionLabel", "Texture from Media Profile"));
	{
		bool bNoMediaSources = true;
		for (int32 Index = 0; Index < ActiveMediaProfile->NumMediaSources(); ++Index)
		{
			if (UMediaSource* MediaSource = ActiveMediaProfile->GetMediaSource(Index))
			{
				bNoMediaSources = false;

				MenuBuilder.AddMenuEntry(
					FText::FromString(ActiveMediaProfile->GetLabelForMediaSource(Index)),
					FText::GetEmpty(),
					FSlateIconFinder::FindIconForClass(MediaSource->GetClass()),
					FUIAction(FExecuteAction::CreateSP(this, &FCompositeLayerPlateCustomization::SetTextureToMediaProfileSource, Index))
				);
			}
		}

		if (bNoMediaSources)
		{
			TSharedRef<SWidget> TextBlock = SNew(STextBlock)
				.Text(LOCTEXT("NoMediaSources", "No Media Sources"))
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 10));
			
			MenuBuilder.AddWidget(TextBlock,FText::GetEmpty());
		}
	}
	MenuBuilder.EndSection();

	MenuBuilder.AddSeparator();
	MenuBuilder.BeginSection(NAME_None);
	{
		MenuBuilder.AddMenuEntry(
			FText::Format(LOCTEXT("OpenActiveMediaProfileLabelFormat", "Open {0}"), FText::FromString(ActiveMediaProfile->GetName())),
			FText::GetEmpty(),
			FSlateIconFinder::FindIconForClass(ActiveMediaProfile->StaticClass()),
			FUIAction(FExecuteAction::CreateSP(this, &FCompositeLayerPlateCustomization::OpenMediaProfile))
		);
	}
	MenuBuilder.EndSection();
	
	return MenuBuilder.MakeWidget();
}

void FCompositeLayerPlateCustomization::SetTextureToMediaProfileSource(int32 InMediaSourceIndex)
{
	UMediaProfile* ActiveMediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile();
	if (!ActiveMediaProfile)
	{
		return;
	}

	if (!IsValid(ActiveMediaProfile->GetMediaSource(InMediaSourceIndex)))
	{
		return;
	}

	UMediaTexture* MediaTexture = ActiveMediaProfile->GetPlaybackManager()->GetSourceMediaTextureFromIndex(InMediaSourceIndex);
	TexturePropertyHandle->SetValue(MediaTexture);
}

void FCompositeLayerPlateCustomization::OpenMediaProfile()
{
	UMediaProfile* ActiveMediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile();
	if (!ActiveMediaProfile)
	{
		return;
	}
	
	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(ActiveMediaProfile);
}

TSharedRef<SWidget> FCompositeLayerPlateCustomization::GetCompositeMeshColumnWidget(const TSoftObjectPtr<AActor>& InActor, const FName& InColumnName)
{
	if (InColumnName == CompositeLayerPlateCustomization::CompositeMeshListColumn_Components)
	{
		return SNew(STextBlock).Text(this, &FCompositeLayerPlateCustomization::GetCompositeMeshComponentsLabel, InActor);
	}
	
	return SNullWidget::NullWidget;
}

FText FCompositeLayerPlateCustomization::GetCompositeMeshComponentsLabel(TSoftObjectPtr<AActor> InActor) const
{
	if (!InActor.IsValid())
	{
		return FText::GetEmpty();
	}
	
	TSharedPtr<IDetailLayoutBuilder> DetailBuilder = CachedDetailBuilder.Pin();
	if (!DetailBuilder.IsValid())
	{
		return FText::GetEmpty();
	}
	
	TArray<TWeakObjectPtr<UCompositeLayerPlate>> Plates = DetailBuilder->GetObjectsOfTypeBeingCustomized<UCompositeLayerPlate>();
	if (Plates.Num() != 1 || !Plates[0].IsValid())
	{
		return FText::GetEmpty();
	}
	
	UCompositeLayerPlate* Plate = Plates[0].Get();
	TArray<UPrimitiveComponent*> CompositeMeshPrimitives = Plate->GetIncludedPrimitivesForActor(InActor);
	
	if (CompositeMeshPrimitives.Num() > 1)
	{
		return FText::Format(LOCTEXT("MultipleComponentsLabelFormat", "{0} Components"), CompositeMeshPrimitives.Num());
	}
	if (CompositeMeshPrimitives.Num() == 1)
	{
		return FText::FromString(CompositeMeshPrimitives[0]->GetName());
	}
	
	return FText::GetEmpty(); 
}

void FCompositeLayerPlateCustomization::OnExtendCompositeMeshAddMenu(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.AddMenuEntry(
		LOCTEXT("PlaceCompositeMeshActorEntryLabel", "Place Composite Mesh Actor"),
		LOCTEXT("PlaceCompositeMeshActorEntryToolTip", "Place a composite mesh actor at the appropriate position in the level"),
		FSlateIcon(FCompositeEditorStyle::Get().GetStyleSetName(), "CompositeEditor.Composure"),
		FUIAction(
			FExecuteAction::CreateSP(this, &FCompositeLayerPlateCustomization::CreateCompositeMeshActor),
			FCanExecuteAction::CreateSP(this, &FCompositeLayerPlateCustomization::CanCreateCompositeMeshActor))
	);
}

void FCompositeLayerPlateCustomization::OnExtendCompositeMeshContextMenu(FMenuBuilder& MenuBuilder, TArray<TSoftObjectPtr<AActor>>& SelectedActors)
{
	if (SelectedActors.Num() != 1)
	{
		return;
	}
	
	TSoftObjectPtr<AActor> Actor = SelectedActors[0];
	if (!Actor.IsValid())
	{
		return;
	}

	MenuBuilder.BeginSection("ComponentSection", LOCTEXT("ComponentSectionLabel", "Component"));
	{
		FMenuEntryParams SelectedActorEntry;
		SelectedActorEntry.LabelOverride = LOCTEXT("SelectedActorEntryLabel", "Selected Actor");
		SelectedActorEntry.ToolTipOverride = LOCTEXT("SelectedActorEntryToolTip", "Select all components of this actor");
		SelectedActorEntry.IconOverride = FSlateIconFinder::FindIconForClass(Actor->GetClass());
		SelectedActorEntry.UserInterfaceActionType = EUserInterfaceActionType::ToggleButton;
		SelectedActorEntry.bShouldCloseWindowAfterMenuSelection = false;
		SelectedActorEntry.DirectActions = FUIAction(
			FExecuteAction::CreateSP(this, &FCompositeLayerPlateCustomization::OnCompositeMeshActorToggled, Actor),
			FCanExecuteAction::CreateSP(this, &FCompositeLayerPlateCustomization::CanToggleCompositeMeshActor, Actor),
			FIsActionChecked::CreateSP(this, &FCompositeLayerPlateCustomization::IsCompositeMeshActorChecked, Actor));
		
		MenuBuilder.AddMenuEntry(SelectedActorEntry);
		
		MenuBuilder.AddSeparator();
		
		const UCompositeCorePluginSettings* Settings = GetDefault<UCompositeCorePluginSettings>();
		TInlineComponentArray<UPrimitiveComponent*> PrimComponents(Actor.Get());

		for (UPrimitiveComponent* PrimitiveComponent : PrimComponents)
		{
			if (Settings && Settings->IsAllowedPrimitiveClass(PrimitiveComponent))
			{
				FMenuEntryParams ComponentEntry;
				ComponentEntry.LabelOverride = FText::FromString(PrimitiveComponent->GetName());
				ComponentEntry.IconOverride = FSlateIconFinder::FindIconForClass(PrimitiveComponent->GetClass());
				ComponentEntry.UserInterfaceActionType = EUserInterfaceActionType::ToggleButton;
				ComponentEntry.bShouldCloseWindowAfterMenuSelection = false;
				ComponentEntry.DirectActions = FUIAction(
					FExecuteAction::CreateSP(this, &FCompositeLayerPlateCustomization::OnCompositeMeshPrimitiveToggled, Actor, PrimitiveComponent),
					FCanExecuteAction(),
					FIsActionChecked::CreateSP(this, &FCompositeLayerPlateCustomization::IsCompositeMeshPrimitiveChecked, Actor, PrimitiveComponent));
		
				MenuBuilder.AddMenuEntry(ComponentEntry);
			}
		}
	}
	MenuBuilder.EndSection();
}

void FCompositeLayerPlateCustomization::OnCompositeMeshActorToggled(TSoftObjectPtr<AActor> InActor)
{
	if (!InActor.IsValid())
	{
		return;
	}
	
	TSharedPtr<IDetailLayoutBuilder> DetailBuilder = CachedDetailBuilder.Pin();
	if (!DetailBuilder.IsValid())
	{
		return;
	}
	
	TArray<TWeakObjectPtr<UCompositeLayerPlate>> Plates = DetailBuilder->GetObjectsOfTypeBeingCustomized<UCompositeLayerPlate>();
	if (Plates.Num() != 1 || !Plates[0].IsValid())
	{
		return;
	}
	
	UCompositeLayerPlate* Plate = Plates[0].Get();
	TArray<UPrimitiveComponent*> CompositeMeshPrimitives = Plate->GetIncludedPrimitivesForActor(InActor);

	FScopedTransaction Transaction(LOCTEXT("ToggleCompositeMeshPrimitives", "Toggle Composite Mesh Actor"));
	Plate->Modify();
	
	// Toggling the whole actor means removing all specifically included primitives so that all valid primitives in the actor are used
	for (UPrimitiveComponent* PrimitiveComponent : CompositeMeshPrimitives)
	{
		Plate->SetPrimitiveIncluded(PrimitiveComponent, false);
	}
}

bool FCompositeLayerPlateCustomization::CanToggleCompositeMeshActor(TSoftObjectPtr<AActor> InActor) const
{
	if (!InActor.IsValid())
	{
		return false;
	}
	
	TSharedPtr<IDetailLayoutBuilder> DetailBuilder = CachedDetailBuilder.Pin();
	if (!DetailBuilder.IsValid())
	{
		return false;
	}
	
	TArray<TWeakObjectPtr<UCompositeLayerPlate>> Plates = DetailBuilder->GetObjectsOfTypeBeingCustomized<UCompositeLayerPlate>();
	if (Plates.Num() != 1 || !Plates[0].IsValid())
	{
		return false;
	}
	
	UCompositeLayerPlate* Plate = Plates[0].Get();
	TArray<UPrimitiveComponent*> CompositeMeshPrimitives = Plate->GetIncludedPrimitivesForActor(InActor);
	
	return !CompositeMeshPrimitives.IsEmpty();
}

bool FCompositeLayerPlateCustomization::IsCompositeMeshActorChecked(TSoftObjectPtr<AActor> InActor) const
{
	if (!InActor.IsValid())
	{
		return false;
	}
	
	TSharedPtr<IDetailLayoutBuilder> DetailBuilder = CachedDetailBuilder.Pin();
	if (!DetailBuilder.IsValid())
	{
		return false;
	}
	
	TArray<TWeakObjectPtr<UCompositeLayerPlate>> Plates = DetailBuilder->GetObjectsOfTypeBeingCustomized<UCompositeLayerPlate>();
	if (Plates.Num() != 1 || !Plates[0].IsValid())
	{
		return false;
	}
	
	UCompositeLayerPlate* Plate = Plates[0].Get();
	TArray<UPrimitiveComponent*> CompositeMeshPrimitives = Plate->GetIncludedPrimitivesForActor(InActor);
	
	return CompositeMeshPrimitives.IsEmpty();
}

void FCompositeLayerPlateCustomization::OnCompositeMeshPrimitiveToggled(TSoftObjectPtr<AActor> InActor, UPrimitiveComponent* InPrimitive)
{
	if (!InActor.IsValid())
	{
		return;
	}
	
	TSharedPtr<IDetailLayoutBuilder> DetailBuilder = CachedDetailBuilder.Pin();
	if (!DetailBuilder.IsValid())
	{
		return;
	}
	
	TArray<TWeakObjectPtr<UCompositeLayerPlate>> Plates = DetailBuilder->GetObjectsOfTypeBeingCustomized<UCompositeLayerPlate>();
	if (Plates.Num() != 1 || !Plates[0].IsValid())
	{
		return;
	}
	
	UCompositeLayerPlate* Plate = Plates[0].Get();
	TArray<UPrimitiveComponent*> CompositeMeshPrimitives = Plate->GetIncludedPrimitivesForActor(InActor);
	
	FScopedTransaction Transaction(LOCTEXT("ToggleCompositeMeshPrimitives", "Toggle Composite Mesh Primitive"));
	Plate->Modify();
	
	const bool bInclude = !CompositeMeshPrimitives.Contains(InPrimitive);
	Plate->SetPrimitiveIncluded(InPrimitive, bInclude);
}

bool FCompositeLayerPlateCustomization::IsCompositeMeshPrimitiveChecked(TSoftObjectPtr<AActor> InActor, UPrimitiveComponent* InPrimitive) const
{
	if (!InActor.IsValid())
	{
		return false;
	}
	
	TSharedPtr<IDetailLayoutBuilder> DetailBuilder = CachedDetailBuilder.Pin();
	if (!DetailBuilder.IsValid())
	{
		return false;
	}
	
	TArray<TWeakObjectPtr<UCompositeLayerPlate>> Plates = DetailBuilder->GetObjectsOfTypeBeingCustomized<UCompositeLayerPlate>();
	if (Plates.Num() != 1 || !Plates[0].IsValid())
	{
		return false;
	}
	
	UCompositeLayerPlate* Plate = Plates[0].Get();
	TArray<UPrimitiveComponent*> CompositeMeshPrimitives = Plate->GetIncludedPrimitivesForActor(InActor);
	
	return CompositeMeshPrimitives.Contains(InPrimitive);
}

void FCompositeLayerPlateCustomization::ApplyMaterialToActor(TSoftObjectPtr<AActor>& InActor, UMaterial* InMaterial)
{
	if (!InActor.IsValid())
	{
		return;
	}
	
	TSharedPtr<IDetailLayoutBuilder> DetailBuilder = CachedDetailBuilder.Pin();
	if (!DetailBuilder.IsValid())
	{
		return;
	}
	
	TArray<TWeakObjectPtr<UCompositeLayerPlate>> Plates = DetailBuilder->GetObjectsOfTypeBeingCustomized<UCompositeLayerPlate>();
	if (Plates.Num() != 1 || !Plates[0].IsValid())
	{
		return;
	}
	
	UCompositeLayerPlate* Plate = Plates[0].Get();
	TArray<UPrimitiveComponent*> CompositeMeshPrimitives = Plate->GetPrimitivesForActor(InActor);
	
	for (UPrimitiveComponent* Primitive : CompositeMeshPrimitives)
	{
		Primitive->Modify();
		const int32 MaterialCount = Primitive->GetNumMaterials();
		for (int32 MaterialIndex = 0; MaterialIndex < MaterialCount; MaterialIndex++)
		{
			Primitive->SetMaterial(MaterialIndex, InMaterial);
		}
	}
}

void FCompositeLayerPlateCustomization::CreateCompositeMeshActor()
{
	TSharedPtr<IDetailLayoutBuilder> PinnedDetailBuilder = CachedDetailBuilder.Pin();
	if (!PinnedDetailBuilder.IsValid())
	{
		return;
	}
	
	TArray<TWeakObjectPtr<UCompositeLayerPlate>> Objects = PinnedDetailBuilder->GetObjectsOfTypeBeingCustomized<UCompositeLayerPlate>();
	if (Objects.Num() != 1)
	{
		return;
	}

	TStrongObjectPtr<UCompositeLayerPlate> Plate = Objects[0].Pin();
	if (!Plate.IsValid())
	{
		return;
	}

	ACompositeActor* CompositeActor = Plate->GetTypedOuter<ACompositeActor>();
	if (!CompositeActor)
	{
		return;
	}

	FTransform SpawnTransform = FTransform::Identity;
	if (UCameraComponent* CameraComponent = CompositeActor->GetCameraComponent())
	{
		// Size of one wall of the composite mesh
		constexpr float MeshSize = 1000.0f;
		
		const float FieldOfView = FMath::DegreesToRadians(CameraComponent->FieldOfView);

		// The distance from the camera a wall of MeshSize needs to be to fill the camera's horizontal field of view
		const float Distance = 0.5f * MeshSize / FMath::Tan(0.5f * FieldOfView);
		
		const FVector Forward = CameraComponent->GetForwardVector();
		const FVector Right = CameraComponent->GetRightVector();
		const FVector Up = CameraComponent->GetUpVector();
		
		const FVector CameraLoc = CameraComponent->GetComponentLocation();

		// Mesh location is set it is horizontally centered with the camera
		const FVector MeshLoc = CameraLoc - 0.333 * MeshSize * Up + (Distance - MeshSize) * Forward;
		
		SpawnTransform.SetLocation(MeshLoc);
		
		FRotator Rotation = CameraComponent->GetComponentRotation();
		// Only preserve the yaw to keep the mesh horizontally level
		Rotation.Pitch = 0.0f;
		Rotation.Roll = 0.0f;
		Rotation.Yaw -= 45.0f; // Additional rotation so that the mesh corner is aligned with the camera direction
		SpawnTransform.SetRotation(Rotation.Quaternion());

		// Increase default mesh scale
		SpawnTransform.SetScale3D(2.0 * FVector::One());
	}

	FScopedTransaction AddCompositeMeshTransaction(LOCTEXT("AddCompositeMeshTransaction", "Add Composite Mesh"));
	ACompositeMeshActor* AddedMeshActor = Cast<ACompositeMeshActor>(CompositeActor->GetWorld()->SpawnActor(ACompositeMeshActor::StaticClass(), &SpawnTransform));
	if (AddedMeshActor)
	{
		Plate->Modify();

		FProperty* CompositeMeshesProperty = FindFProperty<FProperty>(UCompositeLayerPlate::StaticClass(), GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, CompositeMeshes));
		Plate->PreEditChange(CompositeMeshesProperty);

		Plate->CompositeMeshes.Add(AddedMeshActor);

		FPropertyChangedEvent ChangedEvent(CompositeMeshesProperty, EPropertyChangeType::ArrayAdd);
		Plate->PostEditChangeProperty(ChangedEvent);

		if (GEditor)
		{
			GEditor->SelectNone(true, true);
			GEditor->SelectActor(AddedMeshActor, true, true);

			bool bAlignViewport = true;
			if (ULevelEditorSubsystem* LevelEditorSubsystem = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>())
			{
				// Don't align the viewport if there is an active pilot actor, as that will cause the actor to be moved when the viewport
				// camera is moved
				bAlignViewport = !IsValid(LevelEditorSubsystem->GetPilotLevelActor());
			}

			if (bAlignViewport)
			{
				GUnrealEd->Exec(CompositeActor->GetWorld(), TEXT("CAMERA ALIGN ACTIVEVIEWPORTONLY"));
			}
		}
	}
}

bool FCompositeLayerPlateCustomization::CanCreateCompositeMeshActor() const
{
	TSharedPtr<IDetailLayoutBuilder> PinnedDetailBuilder = CachedDetailBuilder.Pin();
	if (!PinnedDetailBuilder.IsValid())
	{
		return false;
	}
	
	TArray<TWeakObjectPtr<UCompositeLayerPlate>> Objects = PinnedDetailBuilder->GetObjectsOfTypeBeingCustomized<UCompositeLayerPlate>();
	if (Objects.Num() != 1)
	{
		return false;
	}

	ACompositeActor* CompositeActor = Objects[0].IsValid() ? Objects[0]->GetTypedOuter<ACompositeActor>() : nullptr;
	if (!CompositeActor)
	{
		return false;
	}
	
	return true;
}

void FCompositeLayerPlateCustomization::OnLayoutSizeChanged()
{
	TSharedPtr<IDetailLayoutBuilder> PinnedDetailBuilder = CachedDetailBuilder.Pin();
	if (PinnedDetailBuilder.IsValid())
	{
		PinnedDetailBuilder->GetPropertyUtilities()->RequestRefresh();
	}
}

#undef LOCTEXT_NAMESPACE
