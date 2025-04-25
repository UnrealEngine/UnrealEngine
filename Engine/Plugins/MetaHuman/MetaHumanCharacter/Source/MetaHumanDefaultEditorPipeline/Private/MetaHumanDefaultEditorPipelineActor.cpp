// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultEditorPipelineActor.h"

#include "MetaHumanCharacterInstance.h"
#include "MetaHumanDefaultPipeline.h"
#include "Item/MetaHumanSkeletalMeshPipeline.h"
#include "Item/MetaHumanOutfitPipeline.h"

#include "ChaosClothAsset/ClothComponent.h"
#include "GroomComponent.h"
#include "Components/SkeletalMeshComponent.h"

namespace UE::MetaHuman::Private
{
	template<typename TComponent, typename TAssemblyData>
	void AssignComponents(
		AMetaHumanDefaultEditorPipelineActor* InActor,
		TArray<TObjectPtr<TComponent>>& InOutComponents,
		const TArray<TAssemblyData>& InAssemblyData,
		USceneComponent* InParentComponent,
		TFunction<void(const TAssemblyData&, TObjectPtr<TComponent>)> InUpdateFun)
	{
		// Remove unneeded components
		for (int32 Index = InAssemblyData.Num(); Index < InOutComponents.Num(); Index++)
		{
			InOutComponents[Index]->DestroyComponent();
		}

		// Remove unneeded entries and create new ones if needed
		InOutComponents.SetNum(InAssemblyData.Num());

		for (int32 Index = 0; Index < InOutComponents.Num(); Index++)
		{
			if (InOutComponents[Index] == nullptr)
			{
				TComponent* NewComponent = NewObject<TComponent>(InActor);
				InActor->AddInstanceComponent(NewComponent);
				NewComponent->AttachToComponent(InParentComponent, FAttachmentTransformRules::KeepRelativeTransform);
				NewComponent->RegisterComponent();

				InOutComponents[Index] = NewComponent;
			}

			InUpdateFun(InAssemblyData[Index], InOutComponents[Index]);
		}
	}
}

AMetaHumanDefaultEditorPipelineActor::AMetaHumanDefaultEditorPipelineActor()
{
	HairComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Hair"));
	EyebrowsComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Eyebrows"));
	BeardComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Beard"));
	MustacheComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Mustache"));
	EyelashesComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Eyelashes"));
	PeachfuzzComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Peachfuzz"));
	
	HairComponent->SetupAttachment(FaceComponent);
	EyebrowsComponent->SetupAttachment(FaceComponent);
	BeardComponent->SetupAttachment(FaceComponent);
	MustacheComponent->SetupAttachment(FaceComponent);
	EyelashesComponent->SetupAttachment(FaceComponent);
	PeachfuzzComponent->SetupAttachment(FaceComponent);
}

void AMetaHumanDefaultEditorPipelineActor::InitializeMetaHumanCharacterEditorActor(
	TNotNull<const UMetaHumanCharacterInstance*> InCharacterInstance,
	TNotNull<UMetaHumanCharacter*> InCharacter,
	TNotNull<USkeletalMesh*> InFaceMesh,
	TNotNull<USkeletalMesh*> InBodyMesh,
	int32 InNumLODs,
	const TArray<int32>& InFaceLODMapping,
	const TArray<int32>& InBodyLODMapping)
{
	Super::InitializeMetaHumanCharacterEditorActor(InCharacterInstance, InCharacter, InFaceMesh, InBodyMesh, InNumLODs, InFaceLODMapping, InBodyLODMapping);

	OnInstanceUpdated();

	CharacterInstance->OnInstanceUpdatedNative.AddUObject(this, &AMetaHumanDefaultEditorPipelineActor::OnInstanceUpdated);
}

void AMetaHumanDefaultEditorPipelineActor::OnInstanceUpdated()
{
	if (!CharacterInstance->GetAssemblyOutput().GetPtr<FMetaHumanDefaultAssemblyOutput>())
	{
		// No assembly output yet
		return;
	}

	const FMetaHumanDefaultAssemblyOutput& AssemblyOutput = CharacterInstance->GetAssemblyOutput().Get<FMetaHumanDefaultAssemblyOutput>();

	UMetaHumanGroomPipeline::ApplyGroomAssemblyOutputToGroomComponent(AssemblyOutput.Hair, HairComponent);
	UMetaHumanGroomPipeline::ApplyGroomAssemblyOutputToGroomComponent(AssemblyOutput.Eyebrows, EyebrowsComponent);
	UMetaHumanGroomPipeline::ApplyGroomAssemblyOutputToGroomComponent(AssemblyOutput.Beard, BeardComponent);
	UMetaHumanGroomPipeline::ApplyGroomAssemblyOutputToGroomComponent(AssemblyOutput.Mustache, MustacheComponent);
	UMetaHumanGroomPipeline::ApplyGroomAssemblyOutputToGroomComponent(AssemblyOutput.Eyelashes, EyelashesComponent);
	UMetaHumanGroomPipeline::ApplyGroomAssemblyOutputToGroomComponent(AssemblyOutput.Peachfuzz, PeachfuzzComponent);

	// Set up cloth and skeletal mesh components for outfits
	{
		TArray<FMetaHumanOutfitPipelineAssemblyOutput> OutfitAssetClothData;
		TArray<FMetaHumanOutfitPipelineAssemblyOutput> SkeletalMeshClothData;
		OutfitAssetClothData.Reserve(AssemblyOutput.ClothData.Num());
		SkeletalMeshClothData.Reserve(AssemblyOutput.ClothData.Num());
	
		for (const FMetaHumanOutfitPipelineAssemblyOutput& ClothData : AssemblyOutput.ClothData)
		{
			if (ClothData.Outfit)
			{
				OutfitAssetClothData.Add(ClothData);
			}
			else if (ClothData.OutfitMesh)
			{
				SkeletalMeshClothData.Add(ClothData);
			}
		}

		UE::MetaHuman::Private::AssignComponents<UChaosClothComponent, FMetaHumanOutfitPipelineAssemblyOutput>(
			this,
			ClothComponents,
			OutfitAssetClothData,
			BodyComponent,
			[](const FMetaHumanOutfitPipelineAssemblyOutput& AssemblyData, TObjectPtr<UChaosClothComponent> Component)
			{
				UMetaHumanOutfitPipeline::ApplyOutfitAssemblyOutputToClothComponent(AssemblyData, Component);
			});

		UE::MetaHuman::Private::AssignComponents<USkeletalMeshComponent, FMetaHumanOutfitPipelineAssemblyOutput>(
			this,
			OutfitMeshComponents,
			SkeletalMeshClothData,
			BodyComponent,
			[](const FMetaHumanOutfitPipelineAssemblyOutput& AssemblyData, TObjectPtr<USkeletalMeshComponent> Component)
			{
				UMetaHumanOutfitPipeline::ApplyOutfitAssemblyOutputToMeshComponent(AssemblyData, Component);
			});
	}

	// Set up skeletal mesh components
	UE::MetaHuman::Private::AssignComponents<USkeletalMeshComponent, FMetaHumanSkeletalMeshPipelineAssemblyOutput>(
		this,
		SkeletalMeshComponents,
		AssemblyOutput.SkeletalMeshData,
		BodyComponent,
		[this](const FMetaHumanSkeletalMeshPipelineAssemblyOutput& AssemblyData, TObjectPtr<USkeletalMeshComponent> Component)
		{
			UMetaHumanSkeletalMeshPipeline::ApplySkeletalMeshAssemblyOutputToSkeletalMeshComponent(AssemblyData, Component, BodyComponent);
		});
}
