// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeEditorLibrary.h"

#include "ActorFactories/ActorFactory.h"
#include "Camera/CameraComponent.h"
#include "Components/PrimitiveComponent.h"
#include "CompositeActor.h"
#include "CompositeAnalytics.h"
#include "CompositeDepthMeshActor.h"
#include "CompositeMaterialOverrideAssetUserData.h"
#include "CompositeMeshActor.h"
#include "CompositeSkySphereActor.h"
#include "Editor.h"
#include "Layers/CompositeLayerBase.h"
#include "Layers/CompositeLayerMainRender.h"
#include "Layers/CompositeLayerPlate.h"
#include "Layers/CompositeLayerShadowReflection.h"
#include "Materials/MaterialInterface.h"
#include "Passes/CompositePassBase.h"
#include "ScopedTransaction.h"
#include "UI/CompositeEditorPanelWorld.h"
#include "UI/CompositeEditorPanelSettings.h"
#include "UI/CompositeLayerPassListOwner.h"
#include "UI/CompositePlatePassListOwner.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CompositeEditorLibrary)

#define LOCTEXT_NAMESPACE "CompositeEditorLibrary"

namespace UE::CompositeEditor::Private
{
	static void NotifyCompositeLayersChanged(
		ACompositeActor& CompositeActor, FProperty* CompositeLayersProperty, EPropertyChangeType::Type ChangeType)
	{
		FEditPropertyChain EditChain;
		EditChain.AddTail(CompositeLayersProperty);
		EditChain.SetActivePropertyNode(CompositeLayersProperty);

		FPropertyChangedEvent ChangeEvent(CompositeLayersProperty, ChangeType);
		FPropertyChangedChainEvent ChainEvent(EditChain, ChangeEvent);
		CompositeActor.PostEditChangeChainProperty(ChainEvent);
	}

	static TSharedPtr<ICompositePassListOwner> MakePassListOwner(UCompositeLayerBase* Layer)
	{
		if (UCompositeLayerPlate* Plate = Cast<UCompositeLayerPlate>(Layer))
		{
			return MakeShared<FCompositePlatePassListOwner>(Plate);
		}
		return MakeShared<FCompositeLayerPassListOwner>(Layer);
	}

	static int32 GetPassGroupIndex(const UCompositeLayerBase* Layer, ECompositeEditorPassGroup Group)
	{
		if (Layer->IsA<UCompositeLayerPlate>())
		{
			return static_cast<int32>(Group);
		}
		return Group == ECompositeEditorPassGroup::Layer ? INDEX_NONE : MAX_int32;
	}

	static bool FindPass(
		ICompositePassListOwner& Owner,
		const UCompositeLayerBase* Layer,
		const UCompositePassBase* Pass,
		int32& OutGroupIndex,
		int32& OutPassIndex)
	{
		const int32 FirstGroup = Layer->IsA<UCompositeLayerPlate>() ? 0 : INDEX_NONE;
		const int32 LastGroup = Layer->IsA<UCompositeLayerPlate>() ? 1 : INDEX_NONE;
		for (int32 GroupIndex = FirstGroup; GroupIndex <= LastGroup; ++GroupIndex)
		{
			const TArray<TObjectPtr<UCompositePassBase>>& Passes = Owner.GetPassesForGroup(GroupIndex);
			const int32 PassIndex = Passes.IndexOfByKey(Pass);
			if (PassIndex != INDEX_NONE)
			{
				OutGroupIndex = GroupIndex;
				OutPassIndex = PassIndex;
				return true;
			}
		}
		return false;
	}
}

ACompositeActor* UCompositeEditorLibrary::CreateDefaultCompositeActor()
{
	UWorld* World = CompositeEditorPanelWorld::GetEditorWorld();
	if (!World)
	{
		return nullptr;
	}

	FScopedTransaction Transaction(LOCTEXT("CreateDefaultCompositeActor", "Add Composite Actor"));
	ACompositeActor* CompositeActor = nullptr;
	if (GEditor)
	{
		if (UActorFactory* ActorFactory = GEditor->FindActorFactoryForActorClass(ACompositeActor::StaticClass()))
		{
			CompositeActor = Cast<ACompositeActor>(
				ActorFactory->CreateActor(ACompositeActor::StaticClass(), World->GetCurrentLevel(), FTransform::Identity));
		}
	}

	if (!CompositeActor)
	{
		CompositeActor = World->SpawnActor<ACompositeActor>();
		if (CompositeActor)
		{
			UCompositeLayerMainRender* MainRender = NewObject<UCompositeLayerMainRender>(
				CompositeActor, TEXT("MainRenderLayer"), RF_Transactional);
			UCompositeLayerShadowReflection* ShadowReflection = NewObject<UCompositeLayerShadowReflection>(
				CompositeActor, TEXT("ShadowReflectionLayer"), RF_Transactional);
			UCompositeLayerPlate* Plate = NewObject<UCompositeLayerPlate>(
				CompositeActor, TEXT("PlateLayer"), RF_Transactional);
			ShadowReflection->SetIsEnabled(false);
			CompositeActor->SetCompositeLayers({ MainRender, ShadowReflection, Plate });
		}
	}

	return CompositeActor;
}

UMaterialInterface* UCompositeEditorLibrary::ResolveDefaultCompositeMeshMaterial()
{
	const UCompositeEditorPanelSettings* Settings = GetDefault<UCompositeEditorPanelSettings>();
	if (!Settings || !Settings->bAutoApplyCompositeMeshMaterial)
	{
		return nullptr;
	}

	switch (Settings->CompositeMeshMaterialType)
	{
	case ECompositeMeshAppliedMaterialType::LitMaskedMaterial:
		return LoadObject<UMaterialInterface>(nullptr, TEXT("/Composite/Materials/M_CompositeMesh_Lit_Masked.M_CompositeMesh_Lit_Masked"));

	case ECompositeMeshAppliedMaterialType::UnlitAlphaMaterial:
		return LoadObject<UMaterialInterface>(nullptr, TEXT("/Composite/Materials/M_CompositeMesh_Unlit_AlphaComposite.M_CompositeMesh_Unlit_AlphaComposite"));

	case ECompositeMeshAppliedMaterialType::CustomMaterial:
		return Settings->CustomCompositeMeshMaterial.LoadSynchronous();
	}

	return nullptr;
}

bool UCompositeEditorLibrary::ApplyCompositeMeshMaterialWithEditorDefaults(UCompositeLayerPlate* Plate, AActor* Actor)
{
	if (!IsValid(Plate) || !IsValid(Actor))
	{
		return false;
	}

	const UCompositeEditorPanelSettings* Settings = GetDefault<UCompositeEditorPanelSettings>();
	if (!Settings || !Settings->bAutoApplyCompositeMeshMaterial)
	{
		return true;
	}

	// Depth mesh actors manage their own specialized material.
	if (Actor->IsA<ACompositeDepthMeshActor>())
	{
		return true;
	}

	UMaterialInterface* Material = ResolveDefaultCompositeMeshMaterial();
	if (!IsValid(Material))
	{
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("ApplyCompositeMeshMaterialWithEditorDefaults", "Apply Composite Mesh Material"));
	for (UPrimitiveComponent* Primitive : Plate->GetPrimitivesForActor(Actor))
	{
		if (IsValid(Primitive))
		{
			UCompositeMaterialOverrideAssetUserData::ApplyMaterial(*Primitive, Material);
		}
	}

	// Replacing materials discards the MIDs carrying the plate texture and projection parameters.
	Plate->UpdateCompositeMeshes();

	return true;
}

bool UCompositeEditorLibrary::AddCompositeMeshWithEditorDefaults(UCompositeLayerPlate* Plate, AActor* Actor)
{
	if (!IsValid(Plate) || !IsValid(Actor))
	{
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("AddCompositeMeshWithEditorDefaults", "Add Composite Mesh"));
	Plate->Modify();

	FProperty* CompositeMeshesProperty = FindFProperty<FProperty>(
		UCompositeLayerPlate::StaticClass(), GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, CompositeMeshes));
	check(CompositeMeshesProperty);
	Plate->PreEditChange(CompositeMeshesProperty);

	const bool bAlreadyRegistered = Plate->CompositeMeshes.Contains(Actor);
	if (!bAlreadyRegistered)
	{
		Plate->CompositeMeshes.Add(Actor);
	}

	// Apply after insertion so GetPrimitivesForActor can resolve the actor through plate membership.
	ApplyCompositeMeshMaterialWithEditorDefaults(Plate, Actor);

	FPropertyChangedEvent ChangedEvent(
		CompositeMeshesProperty, bAlreadyRegistered ? EPropertyChangeType::ValueSet : EPropertyChangeType::ArrayAdd);
	Plate->PostEditChangeProperty(ChangedEvent);
	return Plate->CompositeMeshes.Contains(Actor);
}

ACompositeMeshActor* UCompositeEditorLibrary::CreateAndAddCompositeMeshActor(UCompositeLayerPlate* Plate)
{
	if (!IsValid(Plate))
	{
		return nullptr;
	}

	ACompositeActor* CompositeActor = Plate->GetTypedOuter<ACompositeActor>();
	if (!IsValid(CompositeActor) || !CompositeActor->GetWorld())
	{
		return nullptr;
	}

	FTransform SpawnTransform = FTransform::Identity;
	if (UCameraComponent* CameraComponent = CompositeActor->GetCameraComponent())
	{
		constexpr float MeshSize = 1000.0f;
		const float FieldOfView = FMath::DegreesToRadians(CameraComponent->FieldOfView);
		const float Distance = 0.5f * MeshSize / FMath::Tan(0.5f * FieldOfView);
		const FVector MeshLocation = CameraComponent->GetComponentLocation()
			- 0.333f * MeshSize * CameraComponent->GetUpVector()
			+ (Distance - MeshSize) * CameraComponent->GetForwardVector();
		SpawnTransform.SetLocation(MeshLocation);

		FRotator Rotation = CameraComponent->GetComponentRotation();
		Rotation.Pitch = 0.0f;
		Rotation.Roll = 0.0f;
		Rotation.Yaw -= 45.0f;
		SpawnTransform.SetRotation(Rotation.Quaternion());
		SpawnTransform.SetScale3D(2.0f * FVector::One());
	}

	FScopedTransaction Transaction(LOCTEXT("CreateAndAddCompositeMeshActor", "Add Composite Mesh"));
	ACompositeMeshActor* MeshActor = CompositeActor->GetWorld()->SpawnActor<ACompositeMeshActor>(
		ACompositeMeshActor::StaticClass(), SpawnTransform);
	if (!MeshActor || !AddCompositeMeshWithEditorDefaults(Plate, MeshActor))
	{
		if (MeshActor)
		{
			MeshActor->Destroy();
		}
		return nullptr;
	}
	return MeshActor;
}

ACompositeDepthMeshActor* UCompositeEditorLibrary::CreateAndAddCompositeDepthMeshActor(UCompositeLayerPlate* Plate)
{
	if (!IsValid(Plate))
	{
		return nullptr;
	}

	ACompositeActor* CompositeActor = Plate->GetTypedOuter<ACompositeActor>();
	if (!IsValid(CompositeActor) || !CompositeActor->GetWorld())
	{
		return nullptr;
	}

	FScopedTransaction Transaction(LOCTEXT("CreateAndAddCompositeDepthMeshActor", "Add Composite Depth Mesh"));
	ACompositeDepthMeshActor* DepthMeshActor = CompositeActor->GetWorld()->SpawnActor<ACompositeDepthMeshActor>();
	if (!DepthMeshActor || !AddCompositeMeshWithEditorDefaults(Plate, DepthMeshActor))
	{
		if (DepthMeshActor)
		{
			DepthMeshActor->Destroy();
		}
		return nullptr;
	}
	return DepthMeshActor;
}

ACompositeSkySphereActor* UCompositeEditorLibrary::CreateSkySphereForPlate(UCompositeLayerPlate* Plate)
{
	if (!IsValid(Plate))
	{
		return nullptr;
	}

	ACompositeActor* CompositeActor = Plate->GetTypedOuter<ACompositeActor>();
	UWorld* World = IsValid(CompositeActor) ? CompositeActor->GetWorld() : nullptr;
	if (!World || !IsValid(Plate->GetTexture()))
	{
		return nullptr;
	}

	FScopedTransaction Transaction(LOCTEXT("CreateSkySphereForPlate", "Place Composite Sky Sphere"));
	ACompositeSkySphereActor* SkySphereActor = World->SpawnActorDeferred<ACompositeSkySphereActor>(
		ACompositeSkySphereActor::StaticClass(), FTransform::Identity);
	if (SkySphereActor)
	{
		SkySphereActor->SetTexture(Plate->GetTexture());
		SkySphereActor->FinishSpawning(FTransform::Identity);
	}
	return SkySphereActor;
}

UCompositeLayerBase* UCompositeEditorLibrary::AddLayer(
	ACompositeActor* CompositeActor,
	TSubclassOf<UCompositeLayerBase> LayerClass,
	int32 Index)
{
	if (!IsValid(CompositeActor) || !IsValid(LayerClass.Get()) || LayerClass->HasAnyClassFlags(CLASS_Abstract))
	{
		return nullptr;
	}

	FScopedTransaction Transaction(LOCTEXT("AddLayer", "Add Layer"));
	CompositeActor->Modify();
	FProperty* CompositeLayersProperty = FindFProperty<FProperty>(
		ACompositeActor::StaticClass(), GET_MEMBER_NAME_CHECKED(ACompositeActor, CompositeLayers));
	check(CompositeLayersProperty);
	CompositeActor->PreEditChange(CompositeLayersProperty);

	UCompositeLayerBase* NewLayer = NewObject<UCompositeLayerBase>(
		CompositeActor, LayerClass, NAME_None, RF_Transactional);
	TArray<UCompositeLayerBase*> Layers = CompositeActor->GetCompositeLayers();
	const int32 NewIndex = Index == INDEX_NONE ? Layers.Num() : FMath::Clamp(Index, 0, Layers.Num());
	Layers.Insert(NewLayer, NewIndex);

	TArray<TObjectPtr<UCompositeLayerBase>> NameSiblings;
	NameSiblings.Reserve(Layers.Num());
	for (UCompositeLayerBase* ExistingLayer : Layers)
	{
		NameSiblings.Add(ExistingLayer);
	}
	NewLayer->SetDisplayName(
		UCompositePassBase::MakeUniqueDisplayName(NewLayer->GetDisplayName(), MakeArrayView(NameSiblings), NewLayer));

	CompositeActor->SetCompositeLayers(MoveTemp(Layers));
	UE::CompositeEditor::Private::NotifyCompositeLayersChanged(*CompositeActor, CompositeLayersProperty, EPropertyChangeType::ArrayAdd);
	Composite::Analytics::RecordLayerAdded(*NewLayer);
	return NewLayer;
}

bool UCompositeEditorLibrary::MoveLayer(ACompositeActor* CompositeActor, UCompositeLayerBase* Layer, int32 NewIndex)
{
	if (!IsValid(CompositeActor) || !IsValid(Layer))
	{
		return false;
	}

	TArray<UCompositeLayerBase*> Layers = CompositeActor->GetCompositeLayers();
	const int32 OldIndex = Layers.IndexOfByKey(Layer);
	if (OldIndex == INDEX_NONE)
	{
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("MoveLayer", "Move Layer"));
	CompositeActor->Modify();
	FProperty* CompositeLayersProperty = FindFProperty<FProperty>(
		ACompositeActor::StaticClass(), GET_MEMBER_NAME_CHECKED(ACompositeActor, CompositeLayers));
	check(CompositeLayersProperty);
	CompositeActor->PreEditChange(CompositeLayersProperty);
	Layers.RemoveAt(OldIndex);
	Layers.Insert(Layer, FMath::Clamp(NewIndex, 0, Layers.Num()));
	CompositeActor->SetCompositeLayers(MoveTemp(Layers));
	UE::CompositeEditor::Private::NotifyCompositeLayersChanged(*CompositeActor, CompositeLayersProperty, EPropertyChangeType::ArrayMove);
	return true;
}

bool UCompositeEditorLibrary::RemoveLayer(ACompositeActor* CompositeActor, UCompositeLayerBase* Layer)
{
	if (!IsValid(CompositeActor) || !IsValid(Layer))
	{
		return false;
	}

	const int32 LayerIndex = CompositeActor->CompositeLayers.IndexOfByKey(Layer);
	if (LayerIndex == INDEX_NONE)
	{
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("RemoveLayer", "Remove Layer"));
	CompositeActor->Modify();
	Layer->Modify();
	FProperty* CompositeLayersProperty = FindFProperty<FProperty>(
		ACompositeActor::StaticClass(), GET_MEMBER_NAME_CHECKED(ACompositeActor, CompositeLayers));
	check(CompositeLayersProperty);
	CompositeActor->PreEditChange(CompositeLayersProperty);
	Layer->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
	CompositeActor->CompositeLayers.RemoveAt(LayerIndex);
	UE::CompositeEditor::Private::NotifyCompositeLayersChanged(*CompositeActor, CompositeLayersProperty, EPropertyChangeType::ArrayRemove);
	return true;
}

UCompositePassBase* UCompositeEditorLibrary::AddPass(
	UCompositeLayerBase* Layer,
	TSubclassOf<UCompositePassBase> PassClass,
	ECompositeEditorPassGroup Group,
	int32 Index)
{
	if (!IsValid(Layer) || !IsValid(PassClass.Get()) || PassClass->HasAnyClassFlags(CLASS_Abstract)
		|| PassClass->IsChildOf<UCompositeLayerBase>())
	{
		return nullptr;
	}

	TSharedPtr<ICompositePassListOwner> Owner = UE::CompositeEditor::Private::MakePassListOwner(Layer);
	const int32 GroupIndex = UE::CompositeEditor::Private::GetPassGroupIndex(Layer, Group);
	if (!Owner.IsValid() || GroupIndex == MAX_int32)
	{
		return nullptr;
	}

	TArray<TObjectPtr<UCompositePassBase>>& Passes = Owner->GetPassesForGroup(GroupIndex);
	const int32 NewIndex = Index == INDEX_NONE ? Passes.Num() : FMath::Clamp(Index, 0, Passes.Num());
	if (!Owner->CanAddPass(PassClass, GroupIndex, NewIndex))
	{
		return nullptr;
	}

	FScopedTransaction Transaction(LOCTEXT("AddPass", "Add Pass"));
	const int32 AddedIndex = Owner->AddPass(PassClass, GroupIndex, NewIndex);
	UCompositePassBase* NewPass = Owner->GetPass(GroupIndex, AddedIndex);
	if (NewPass)
	{
		NewPass->SetDisplayName(
			UCompositePassBase::MakeUniqueDisplayName(NewPass->GetDisplayName(), MakeArrayView(Passes), NewPass));
		Composite::Analytics::RecordPassAdded(*NewPass);
	}
	return NewPass;
}

bool UCompositeEditorLibrary::MovePass(
	UCompositeLayerBase* Layer,
	UCompositePassBase* Pass,
	ECompositeEditorPassGroup NewGroup,
	int32 NewIndex)
{
	if (!IsValid(Layer) || !IsValid(Pass))
	{
		return false;
	}

	TSharedPtr<ICompositePassListOwner> Owner = UE::CompositeEditor::Private::MakePassListOwner(Layer);
	const int32 DestinationGroup = UE::CompositeEditor::Private::GetPassGroupIndex(Layer, NewGroup);
	int32 SourceGroup = INDEX_NONE;
	int32 SourceIndex = INDEX_NONE;
	if (!Owner.IsValid() || DestinationGroup == MAX_int32
		|| !UE::CompositeEditor::Private::FindPass(*Owner, Layer, Pass, SourceGroup, SourceIndex))
	{
		return false;
	}

	TArray<TObjectPtr<UCompositePassBase>>& DestinationPasses = Owner->GetPassesForGroup(DestinationGroup);
	const int32 ClampedIndex = FMath::Clamp(NewIndex, 0, DestinationPasses.Num() - (SourceGroup == DestinationGroup ? 1 : 0));
	if (!Owner->CanAddPass(Pass->GetClass(), DestinationGroup, ClampedIndex))
	{
		return false;
	}
	FScopedTransaction Transaction(LOCTEXT("MovePass", "Move Pass"));
	Owner->MovePass(SourceGroup, SourceIndex, DestinationGroup, ClampedIndex);
	return true;
}

bool UCompositeEditorLibrary::RemovePass(UCompositeLayerBase* Layer, UCompositePassBase* Pass)
{
	if (!IsValid(Layer) || !IsValid(Pass))
	{
		return false;
	}

	TSharedPtr<ICompositePassListOwner> Owner = UE::CompositeEditor::Private::MakePassListOwner(Layer);
	int32 GroupIndex = INDEX_NONE;
	int32 PassIndex = INDEX_NONE;
	if (!Owner.IsValid() || !UE::CompositeEditor::Private::FindPass(*Owner, Layer, Pass, GroupIndex, PassIndex))
	{
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("RemovePass", "Remove Pass"));
	Owner->RemovePasses(GroupIndex, { PassIndex });
	return true;
}

#undef LOCTEXT_NAMESPACE
