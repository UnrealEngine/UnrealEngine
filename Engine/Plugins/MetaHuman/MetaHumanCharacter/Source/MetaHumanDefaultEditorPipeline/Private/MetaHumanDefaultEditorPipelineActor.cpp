// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultEditorPipelineActor.h"

#include "MetaHumanCharacterInstance.h"
#include "MetaHumanDefaultPipeline.h"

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

	HairComponent->SetGroomAsset(AssemblyOutput.HairGroomBinding ? AssemblyOutput.HairGroomBinding->GetGroom() : nullptr);
	HairComponent->SetBindingAsset(AssemblyOutput.HairGroomBinding);

	EyebrowsComponent->SetGroomAsset(AssemblyOutput.EyebrowsGroomBinding ? AssemblyOutput.EyebrowsGroomBinding->GetGroom() : nullptr);
	EyebrowsComponent->SetBindingAsset(AssemblyOutput.EyebrowsGroomBinding);

	BeardComponent->SetGroomAsset(AssemblyOutput.BeardGroomBinding ? AssemblyOutput.BeardGroomBinding->GetGroom() : nullptr);
	BeardComponent->SetBindingAsset(AssemblyOutput.BeardGroomBinding);

	MustacheComponent->SetGroomAsset(AssemblyOutput.MustacheGroomBinding ? AssemblyOutput.MustacheGroomBinding->GetGroom() : nullptr);
	MustacheComponent->SetBindingAsset(AssemblyOutput.MustacheGroomBinding);

	EyelashesComponent->SetGroomAsset(AssemblyOutput.EyelashesGroomBinding ? AssemblyOutput.EyelashesGroomBinding->GetGroom() : nullptr);
	EyelashesComponent->SetBindingAsset(AssemblyOutput.EyelashesGroomBinding);

	PeachfuzzComponent->SetGroomAsset(AssemblyOutput.PeachfuzzGroomBinding ? AssemblyOutput.PeachfuzzGroomBinding->GetGroom() : nullptr);
	PeachfuzzComponent->SetBindingAsset(AssemblyOutput.PeachfuzzGroomBinding);
	
	// Set up cloth components
	{
		// Remove unneeded components
		for (int32 Index = AssemblyOutput.ClothAssets.Num(); Index < ClothComponents.Num(); Index++)
		{
			ClothComponents[Index]->DestroyComponent();
		}

		// Remove unneeded entries and create new ones if needed
		ClothComponents.SetNum(AssemblyOutput.ClothAssets.Num());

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

			ClothComponents[Index]->SetAsset(AssemblyOutput.ClothAssets[Index]);
		}
	}
}
