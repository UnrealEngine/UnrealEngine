// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeLayerPlateCustomization.h"

#include "CompositeActor.h"
#include "CompositeEditorStyle.h"
#include "CompositeMeshActor.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "IDetailGroup.h"
#include "IPropertyUtilities.h"
#include "ScopedTransaction.h"
#include "UnrealEdGlobals.h"
#include "Camera/CameraComponent.h"
#include "Editor/UnrealEdEngine.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Layers/CompositeLayerPlate.h"
#include "UI/SCompositeActorPickerTable.h"
#include "UI/SCompositePlatePassPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FCompositeLayerPlateCustomization"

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

	DetailLayout.HideProperty(GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, CompositeMeshes));
	DetailLayout.HideProperty(GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, MediaPasses));
	DetailLayout.HideProperty(GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, LayerPasses));
	
	IDetailCategoryBuilder& PlateCategory = DetailLayout.EditCategoryAllowNone(NAME_None);

	// Add all default simple properties ahead of the custom group
	TArray<TSharedRef<IPropertyHandle>> PlateProperties;
	PlateCategory.GetDefaultProperties(PlateProperties, /* bSimpleProperties */ true, /* bAdvancedProperties */ false);
	for (const TSharedRef<IPropertyHandle>& Property : PlateProperties)
	{
		if (!Property->IsCustomized())
		{
			PlateCategory.AddProperty(Property);
		}
	}
	
	if (Objects.Num() == 1 && Objects[0].IsValid())
	{
		UCompositeLayerPlate* Plate = Cast<UCompositeLayerPlate>(Objects[0].Get());

		IDetailGroup& ActorListGroup = PlateCategory.AddGroup("CompositeMeshContent", LOCTEXT("CompositeMeshGroupName", "Composite Mesh Content"), false, true);
		FCompositeActorPickerListRef ActorListRef(Plate, GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, CompositeMeshes), &Plate->CompositeMeshes);
		
		ActorListGroup.AddWidgetRow()
		.WholeRowContent()
		[
			SNew(SCompositeActorPickerTable, ActorListRef)
			.OnExtendAddMenu(this, &FCompositeLayerPlateCustomization::OnExtendCompositeMeshAddMenu)
			.OnLayoutSizeChanged(this, &FCompositeLayerPlateCustomization::OnLayoutSizeChanged)
		];
		
		IDetailGroup& PassesGroup = PlateCategory.AddGroup("Passes", LOCTEXT("PassesGroupName", "Passes"), false, true);

		PassesGroup.AddWidgetRow()
		.WholeRowContent()
		[
			SNew(SCompositePlatePassPanel, Plate)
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
	if (UCameraComponent* CameraComponent = Cast<UCameraComponent>(CompositeActor->GetCamera().GetComponent(nullptr)))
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

		// Mesh location is set so that the center of the mesh's "front" wall aligns with the camera, and is
		// a distance from it such that the most of the full wall is visible from the camera
		const FVector MeshLoc = CameraLoc - 0.5 * MeshSize * Up - 0.5 * MeshSize * Right + (Distance - MeshSize) * Forward;
		
		SpawnTransform.SetLocation(MeshLoc);
		SpawnTransform.SetRotation(CameraComponent->GetComponentRotation().Quaternion());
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
			GUnrealEd->Exec(CompositeActor->GetWorld(), TEXT("CAMERA ALIGN ACTIVEVIEWPORTONLY"));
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

	ACompositeActor* CompositeActor = Objects[0]->GetTypedOuter<ACompositeActor>();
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
