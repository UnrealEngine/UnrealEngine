// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"
#include "Components/ActorTestSpawner.h"
#include "Components/CompositeMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CompositeActor.h"
#include "CompositeAssetUserData.h"
#include "CompositeMeshActor.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Layers/CompositeLayerMainRender.h"
#include "Layers/CompositeLayerPlate.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/UnrealType.h"

TEST_CLASS_WITH_FLAGS(FCompositePlatePropertyTests, "Composite.UnitTests.PlateProperties",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	TUniquePtr<FActorTestSpawner> Spawner;
	ACompositeActor* Actor = nullptr;
	UCompositeLayerPlate* Plate = nullptr;
	AStaticMeshActor* FirstMesh = nullptr;
	AStaticMeshActor* SecondMesh = nullptr;

	BEFORE_EACH()
	{
		Spawner = MakeUnique<FActorTestSpawner>();
		Actor = &Spawner->SpawnActor<ACompositeActor>();
		FirstMesh = &Spawner->SpawnActor<AStaticMeshActor>();
		SecondMesh = &Spawner->SpawnActor<AStaticMeshActor>();
		Plate = NewObject<UCompositeLayerPlate>(Actor);
		Actor->SetCompositeLayers({ Plate });
	}

	AFTER_EACH()
	{
		Actor->SetCompositeLayers({});
		Spawner.Reset();
	}

	TEST_METHOD(BlueprintAndEditorReplacementReleaseOldMeshesImmediately)
	{
		for (bool bEditorEdit : { false, true })
		{
			Plate->SetCompositeMeshes({ FirstMesh });
			ASSERT_THAT(IsTrue(FirstMesh->GetStaticMeshComponent()->bHoldout));

			if (bEditorEdit)
			{
				FArrayProperty* Property = FindFProperty<FArrayProperty>(Plate->GetClass(), TEXT("CompositeMeshes"));
				ASSERT_THAT(IsNotNull(Property));
				Plate->PreEditChange(Property);
				*Property->ContainerPtrToValuePtr<TArray<TSoftObjectPtr<AActor>>>(Plate) = { SecondMesh };
				FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
				Plate->PostEditChangeProperty(Event);
			}
			else
			{
				Plate->SetCompositeMeshes({ SecondMesh });
			}

			ASSERT_THAT(IsFalse(FirstMesh->GetStaticMeshComponent()->bHoldout));
			ASSERT_THAT(IsFalse(FirstMesh->GetStaticMeshComponent()->HasAssetUserDataOfClass(UCompositeAssetUserData::StaticClass())));
			ASSERT_THAT(IsTrue(SecondMesh->GetStaticMeshComponent()->bHoldout));
		}
	}

	TEST_METHOD(SetterPreservesComponentSelectionAndRejectsMeshesUsedByAnotherPlate)
	{
		Plate->SetCompositeMeshes({ FirstMesh });
		Plate->SetPrimitiveIncluded(FirstMesh->GetStaticMeshComponent(), true);
		Plate->SetCompositeMeshes({ FirstMesh, SecondMesh });
		ASSERT_THAT(AreEqual(1, Plate->GetIncludedPrimitivesForActor(FirstMesh).Num()));

		UCompositeLayerPlate* OtherPlate = NewObject<UCompositeLayerPlate>(Actor);
		Actor->SetCompositeLayers({ Plate, OtherPlate });
		OtherPlate->SetCompositeMeshes({ FirstMesh });
		ASSERT_THAT(IsTrue(OtherPlate->GetCompositeMeshes()[0].IsNull()));
		ASSERT_THAT(IsTrue(FirstMesh->GetStaticMeshComponent()->bHoldout));
	}

	TEST_METHOD(LayerStackSetterUpdatesPlateMode)
	{
		UCompositeLayerMainRender* MainRender = NewObject<UCompositeLayerMainRender>(Actor);
		Actor->SetCompositeLayers({ MainRender, Plate });
		ASSERT_THAT(AreEqual(ECompositePlateMode::CompositeMesh, Plate->GetPlateMode()));
		Actor->SetCompositeLayers({ Plate, MainRender });
		ASSERT_THAT(AreEqual(ECompositePlateMode::Texture, Plate->GetPlateMode()));
	}

	TEST_METHOD(TextureAndModeSettersUpdateProjectedMaterialsImmediately)
	{
		ACompositeMeshActor& MeshActor = Spawner->SpawnActor<ACompositeMeshActor>();
		UCompositeMeshComponent* Mesh = MeshActor.FindComponentByClass<UCompositeMeshComponent>();
		ASSERT_THAT(IsNotNull(Mesh));
		Mesh->SetMaterialType(ECompositeMeshMaterialType::DefaultLitMasked);
		Plate->SetCompositeMeshes({ &MeshActor });
		UTexture* Texture = NewObject<UTexture2D>();
		Plate->SetTexture(Texture);
		Plate->SetPlateMode(ECompositePlateMode::Texture);

		UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
		ASSERT_THAT(IsNotNull(Material));
		UTexture* BoundTexture = nullptr;
		ASSERT_THAT(IsTrue(Material->GetTextureParameterValue(FMaterialParameterInfo(TEXT("CompositeTexture")), BoundTexture)));
		ASSERT_THAT(AreEqual(Texture, BoundTexture));
		float Projection = -1.0f;
		ASSERT_THAT(IsTrue(Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("UseCompositeProjection")), Projection)));
		ASSERT_THAT(IsNear(0.0f, Projection, UE_SMALL_NUMBER));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
