// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultEditorPipelineLegacy.h"

#include "Item/MetaHumanGroomPipeline.h"
#include "Item/MetaHumanSkeletalMeshPipeline.h"
#include "Item/MetaHumanOutfitPipeline.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPaletteEditorModule.h"
#include "MetaHumanDefaultPipelineLegacy.h"
#include "ProjectUtilities/MetaHumanProjectUtilities.h"

#include "BlueprintCompilationManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "GroomComponent.h"
#include "SubobjectDataSubsystem.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "GameFramework/Actor.h"
#include "ChaosClothAsset/ClothComponent.h"
#include "Logging/MessageLog.h"
#include "Misc/UObjectToken.h"

#define LOCTEXT_NAMESPACE "MetaHumanDefaultEditorPipelineLegacy"

namespace UE::MetaHuman::Private
{
	bool SetSkeletalMesh(UActorComponent* InComponent, TObjectPtr<USkeletalMesh> InSkelMesh)
	{
		if (USkeletalMeshComponent* SkelMeshComponent = Cast<USkeletalMeshComponent>(InComponent))
		{
			SkelMeshComponent->SetSkeletalMeshAsset(InSkelMesh);

			return true;
		}

		return false;
	}

	void AssignSkeletalMesh(
		UActorComponent* InComponent,
		USkeletalMeshComponent* InLeaderComponent,
		const FMetaHumanSkeletalMeshPipelineAssemblyOutput& InSkelMeshAssemblyOutput)
	{
		if (USkeletalMeshComponent* SkelMeshComponent = Cast<USkeletalMeshComponent>(InComponent))
		{
			UMetaHumanSkeletalMeshPipeline::ApplySkeletalMeshAssemblyOutputToSkeletalMeshComponent(
				InSkelMeshAssemblyOutput,
				SkelMeshComponent,
				InLeaderComponent);
		}
	}

	void AssignGroom(
		UActorComponent* InComponent,
		FMetaHumanGroomPipelineAssemblyOutput FMetaHumanDefaultAssemblyOutput::* InAssemblyStructMember,
		const FMetaHumanDefaultAssemblyOutput* InAssemblyOutput)
	{
		if (UGroomComponent* GroomComponent = Cast<UGroomComponent>(InComponent))
		{
			UMetaHumanGroomPipeline::ApplyGroomAssemblyOutputToGroomComponent(InAssemblyOutput->*InAssemblyStructMember, GroomComponent);
		}
	}
}

UBlueprint* UMetaHumanDefaultEditorPipelineLegacy::WriteActorBlueprint(const FString& InBlueprintPath) const
{
	return WriteActorBlueprintHelper(
		TemplateClass,
		InBlueprintPath,
		// Check if the existing blueprint is compatible
		[this](UBlueprint* InBlueprint) -> bool
		{
			return InBlueprint->ParentClass == GetRuntimePipeline()->GetActorClass();
		},
		// Generate a new one
		[&](UPackage* BPPackage) -> UBlueprint*
		{
			const FString BlueprintShortName = FPackageName::GetShortName(InBlueprintPath);
			UBlueprint* SourceBlueprint = Cast<UBlueprint>(TemplateClass->ClassGeneratedBy);

			UBlueprint* TargetBlueprint = Cast<UBlueprint>(DuplicateObject(SourceBlueprint, BPPackage, FName(BlueprintShortName)));

			// Copy the metadata
			if (TargetBlueprint)
			{
				UE::MetaHuman::FMetaHumanProjectUtilities::CopyVersionMetadata(SourceBlueprint, TargetBlueprint);
			}

			return TargetBlueprint;
		});
}

bool UMetaHumanDefaultEditorPipelineLegacy::UpdateActorBlueprint(const UMetaHumanCharacterInstance* InCharacterInstance, UBlueprint* InBlueprint) const
{
	using namespace UE::MetaHuman::Private;

	if (!InCharacterInstance || !InCharacterInstance->GetAssemblyOutput().IsValid())
	{
		return false;
	}

	const FMetaHumanDefaultAssemblyOutput* AssemblyStruct = InCharacterInstance->GetAssemblyOutput().GetPtr<FMetaHumanDefaultAssemblyOutput>();

	if (!AssemblyStruct)
	{
		return false;
	}

	AActor* ActorCDO = InBlueprint->GeneratedClass->GetDefaultObject<AActor>();

	if (!ActorCDO)
	{
		return false;
	}

	USubobjectDataSubsystem* SubobjectDataSubsystem = USubobjectDataSubsystem::Get();

	TArray<FSubobjectDataHandle> SubobjectDataHandles;
	SubobjectDataSubsystem->GatherSubobjectData(ActorCDO, SubobjectDataHandles);

	if (SubobjectDataHandles.IsEmpty())
	{
		return false;
	}

	// Root subobject handle is always the first one
	FSubobjectDataHandle RootHandle = SubobjectDataHandles[0];

	// Get rid of the duplicate subobject handles (for some reason they're not filtered by default)
	SubobjectDataHandles = TSet(SubobjectDataHandles).Array();

	// Clothing components found on the actor CDO
	TArray<FSubobjectDataHandle> ClothingComponentHandles;

	// Skeletal mesh clothings to update
	TMap<UActorComponent*, const FMetaHumanSkeletalMeshPipelineAssemblyOutput*> SkelMeshClothingComponentToAssemblyOutput;

	FSubobjectDataHandle BodyHandle = FSubobjectDataHandle::InvalidHandle;

	for (const FSubobjectDataHandle& Handle : SubobjectDataHandles)
	{
		if (UActorComponent* ActorComponent = const_cast<UActorComponent*>(Handle.GetData()->GetObjectForBlueprint<UActorComponent>(InBlueprint)))
		{
			FString ComponentName = ActorComponent->GetName();
			ComponentName.RemoveFromEnd(UActorComponent::ComponentTemplateNameSuffix);

			if (ComponentName == TEXT("Face"))
			{
				SetSkeletalMesh(ActorComponent, AssemblyStruct->FaceMesh);
			}
			else if (ComponentName == TEXT("Body"))
			{
				BodyHandle = Handle;
				SetSkeletalMesh(ActorComponent, AssemblyStruct->BodyMesh);
			}
			else if (ComponentName == TEXT("Torso"))
			{
				SkelMeshClothingComponentToAssemblyOutput.Add(ActorComponent, &AssemblyStruct->Top);
			}
			else if (ComponentName == TEXT("Legs"))
			{
				SkelMeshClothingComponentToAssemblyOutput.Add(ActorComponent, &AssemblyStruct->Bottom);
			}
			else if (ComponentName == TEXT("Feet"))
			{
				SkelMeshClothingComponentToAssemblyOutput.Add(ActorComponent, &AssemblyStruct->Shoes);
			}
			else if (ComponentName == TEXT("Hair"))
			{
				AssignGroom(ActorComponent, &FMetaHumanDefaultAssemblyOutput::Hair, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Eyebrows"))
			{
				AssignGroom(ActorComponent, &FMetaHumanDefaultAssemblyOutput::Eyebrows, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Eyelashes"))
			{
				AssignGroom(ActorComponent, &FMetaHumanDefaultAssemblyOutput::Eyelashes, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Mustache"))
			{
				AssignGroom(ActorComponent, &FMetaHumanDefaultAssemblyOutput::Mustache, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Beard"))
			{
				AssignGroom(ActorComponent, &FMetaHumanDefaultAssemblyOutput::Beard, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Fuzz"))
			{
				AssignGroom(ActorComponent, &FMetaHumanDefaultAssemblyOutput::Peachfuzz, AssemblyStruct);
			}
			else if (UChaosClothComponent* ChaosComponent = Cast<UChaosClothComponent>(ActorComponent))
			{
				ClothingComponentHandles.Add(Handle);
			}
		}
	}

	// Set up cloth components
	if (BodyHandle.IsValid())
	{
		if (USkeletalMeshComponent* BodyComponent = const_cast<USkeletalMeshComponent*>(static_cast<const USkeletalMeshComponent*>(BodyHandle.GetData()->GetObjectForBlueprint<UActorComponent>(InBlueprint))))
		{
			for (const TPair<UActorComponent*, const FMetaHumanSkeletalMeshPipelineAssemblyOutput*>& SkelMeshIt : SkelMeshClothingComponentToAssemblyOutput)
			{
				AssignSkeletalMesh(SkelMeshIt.Key, BodyComponent, *SkelMeshIt.Value);
			}
		}

		// While we have too many components, remove one
		while (AssemblyStruct->ClothData.Num() < ClothingComponentHandles.Num())
		{
			SubobjectDataSubsystem->DeleteSubobject(RootHandle, ClothingComponentHandles.Pop(), InBlueprint);
		}

		// While we have too few components, add one
		while (AssemblyStruct->ClothData.Num() > ClothingComponentHandles.Num())
		{
			FAddNewSubobjectParams Params;
			Params.ParentHandle = BodyHandle;
			Params.NewClass = UChaosClothComponent::StaticClass();
			Params.bConformTransformToParent = true;
			Params.BlueprintContext = InBlueprint;

			FText OutFailText;
			FSubobjectDataHandle NewClothComponentHandle = SubobjectDataSubsystem->AddNewSubobject(Params, OutFailText);

			if (!NewClothComponentHandle.IsValid())
			{
				FFormatNamedArguments FormatArguments;
				FormatArguments.Add(TEXT("ErrorMessage"), OutFailText);

				FText Message = FText::Format(
					LOCTEXT("AddBPClothComponentFail", "Unable to add cloth component, error: {ErrorMessage}"),
					FormatArguments);

				FMessageLog(UE::MetaHuman::MessageLogName).Error(Message)
					->AddToken(FUObjectToken::Create(InBlueprint));

				return false;
			}

			ClothingComponentHandles.Add(NewClothComponentHandle);
		}

		// Assign cloth assets to components
		for (int32 ClothingCompIndex = 0; ClothingCompIndex < ClothingComponentHandles.Num(); ++ClothingCompIndex)
		{
			if (UChaosClothComponent* ClothingComponent = const_cast<UChaosClothComponent*>(ClothingComponentHandles[ClothingCompIndex].GetData()->GetObjectForBlueprint<UChaosClothComponent>(InBlueprint)))
			{
				UMetaHumanOutfitPipeline::ApplyOutfitAssemblyOutputToClothComponent(AssemblyStruct->ClothData[ClothingCompIndex], ClothingComponent);
			}
		}
	}

	const FBPCompileRequest Request(InBlueprint, EBlueprintCompileOptions::None, nullptr);
	FBlueprintCompilationManager::CompileSynchronously(Request);

	InBlueprint->MarkPackageDirty();

	return true;
}

#undef LOCTEXT_NAMESPACE
