// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultEditorPipelineLegacy.h"

#include "Item/MetaHumanGroomPipeline.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPaletteEditorModule.h"
#include "MetaHumanDefaultPipelineLegacy.h"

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
	template<typename T>
	bool TryAssignAsset(
		UActorComponent* InComponent,
		TObjectPtr<T> FMetaHumanDefaultAssemblyOutput::* InAssemblyStructBindingMember,
		const FMetaHumanDefaultAssemblyOutput* InAssemblyOutput)
	{
		static_assert(sizeof(T) == 0, "Unsupported type.");
	}

	template<>
	bool TryAssignAsset<USkeletalMesh>(
		UActorComponent* InComponent,
		TObjectPtr<USkeletalMesh> FMetaHumanDefaultAssemblyOutput::* InAssemblyStructBindingMember,
		const FMetaHumanDefaultAssemblyOutput* InAssemblyOutput)
	{
		if (USkeletalMeshComponent* SkelMeshComponent = Cast<USkeletalMeshComponent>(InComponent))
		{
			if (USkeletalMesh* SkelMesh = InAssemblyOutput->*InAssemblyStructBindingMember)
			{
				SkelMeshComponent->SetSkeletalMeshAsset(SkelMesh);

				return true;
			}
		}

		return false;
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

			return Cast<UBlueprint>(DuplicateObject(SourceBlueprint, BPPackage, FName(BlueprintShortName)));
		});
}

bool UMetaHumanDefaultEditorPipelineLegacy::UpdateActorBlueprint(const UMetaHumanCharacterInstance* InCharacterInstance, UBlueprint* InBlueprint) const
{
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

	FSubobjectDataHandle BodyHandle = FSubobjectDataHandle::InvalidHandle;

	for (const FSubobjectDataHandle& Handle : SubobjectDataHandles)
	{
		if (UActorComponent* ActorComponent = const_cast<UActorComponent*>(Handle.GetData()->GetObjectForBlueprint<UActorComponent>(InBlueprint)))
		{
			FString ComponentName = ActorComponent->GetName();
			ComponentName.RemoveFromEnd(UActorComponent::ComponentTemplateNameSuffix);

			using namespace UE::MetaHuman::Private;

			if (ComponentName == TEXT("Face"))
			{
				TryAssignAsset<USkeletalMesh>(ActorComponent, &FMetaHumanDefaultAssemblyOutput::FaceMesh, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Body"))
			{
				BodyHandle = Handle;
				TryAssignAsset<USkeletalMesh>(ActorComponent, &FMetaHumanDefaultAssemblyOutput::BodyMesh, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Torso"))
			{
				TryAssignAsset<USkeletalMesh>(ActorComponent, &FMetaHumanDefaultAssemblyOutput::TopMesh, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Legs"))
			{
				TryAssignAsset<USkeletalMesh>(ActorComponent, &FMetaHumanDefaultAssemblyOutput::BottomMesh, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Feet"))
			{
				TryAssignAsset<USkeletalMesh>(ActorComponent, &FMetaHumanDefaultAssemblyOutput::ShoesMesh, AssemblyStruct);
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
		// While we have too many components, remove one
		while (AssemblyStruct->ClothAssets.Num() < ClothingComponentHandles.Num())
		{
			SubobjectDataSubsystem->DeleteSubobject(RootHandle, ClothingComponentHandles.Pop(), InBlueprint);
		}

		// While we have too few components, add one
		while (AssemblyStruct->ClothAssets.Num() > ClothingComponentHandles.Num())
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
				ClothingComponent->SetAsset(AssemblyStruct->ClothAssets[ClothingCompIndex]);
			}
		}
	}

	const FBPCompileRequest Request(InBlueprint, EBlueprintCompileOptions::None, nullptr);
	FBlueprintCompilationManager::CompileSynchronously(Request);

	InBlueprint->MarkPackageDirty();

	return true;
}

#undef LOCTEXT_NAMESPACE
