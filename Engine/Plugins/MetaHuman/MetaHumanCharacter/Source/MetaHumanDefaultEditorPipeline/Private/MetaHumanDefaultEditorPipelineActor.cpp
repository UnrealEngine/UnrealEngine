// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultEditorPipelineActor.h"

#include "MetaHumanCharacterInstance.h"
#include "MetaHumanDefaultPipeline.h"
#include "Item/MetaHumanSkeletalMeshPipeline.h"
#include "Item/MetaHumanOutfitPipeline.h"

#include "ChaosClothAsset/ClothComponent.h"
#include "GroomComponent.h"
#include "Components/SkeletalMeshComponent.h"

AMetaHumanDefaultEditorPipelineActor::AMetaHumanDefaultEditorPipelineActor()
{
	HairComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Hair"));
	EyebrowsComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Eyebrows"));
	BeardComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Beard"));
	MustacheComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Mustache"));
	EyelashesComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Eyelashes"));
	PeachfuzzComponent = CreateDefaultSubobject<UGroomComponent>(TEXT("Peachfuzz"));
	TopComponent = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Top"));
	BottomComponent = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Bottom"));
	ShoesComponent = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Shoes"));

	HairComponent->SetupAttachment(FaceComponent);
	EyebrowsComponent->SetupAttachment(FaceComponent);
	BeardComponent->SetupAttachment(FaceComponent);
	MustacheComponent->SetupAttachment(FaceComponent);
	EyelashesComponent->SetupAttachment(FaceComponent);
	PeachfuzzComponent->SetupAttachment(FaceComponent);
	TopComponent->SetupAttachment(BodyComponent);
	BottomComponent->SetupAttachment(BodyComponent);
	ShoesComponent->SetupAttachment(BodyComponent);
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

	UMetaHumanSkeletalMeshPipeline::ApplySkeletalMeshAssemblyOutputToSkeletalMeshComponent(AssemblyOutput.Top, TopComponent, BodyComponent);
	UMetaHumanSkeletalMeshPipeline::ApplySkeletalMeshAssemblyOutputToSkeletalMeshComponent(AssemblyOutput.Bottom, BottomComponent, BodyComponent);
	UMetaHumanSkeletalMeshPipeline::ApplySkeletalMeshAssemblyOutputToSkeletalMeshComponent(AssemblyOutput.Shoes, ShoesComponent, BodyComponent);

	// Set up cloth components
	{
		// Remove unneeded components
		for (int32 Index = AssemblyOutput.ClothData.Num(); Index < ClothComponents.Num(); Index++)
		{
			ClothComponents[Index]->DestroyComponent();
		}

		// Remove unneeded entries and create new ones if needed
		ClothComponents.SetNum(AssemblyOutput.ClothData.Num());

		for (int32 Index = 0; Index < ClothComponents.Num(); Index++)
		{
			if (ClothComponents[Index] == nullptr)
			{
				UChaosClothComponent* ClothComponent = NewObject<UChaosClothComponent>(this);
				AddInstanceComponent(ClothComponent);
				ClothComponent->AttachToComponent(BodyComponent, FAttachmentTransformRules::KeepRelativeTransform);
				ClothComponent->RegisterComponent();

				ClothComponents[Index] = ClothComponent;
			}

			UMetaHumanOutfitPipeline::ApplyOutfitAssemblyOutputToClothComponent(AssemblyOutput.ClothData[Index], ClothComponents[Index]);
		}
	}
}
