// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultEditorPipelineLegacy.h"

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
		TObjectPtr<T> FMetaHumanAssemblyOutput::* InAssemblyStructBindingMember,
		const FMetaHumanAssemblyOutput* InAssemblyOutput)
	{
		static_assert(sizeof(T) == 0, "Unsupported type.");
	}

	template<>
	bool TryAssignAsset<USkeletalMesh>(
		UActorComponent* InComponent,
		TObjectPtr<USkeletalMesh> FMetaHumanAssemblyOutput::* InAssemblyStructBindingMember,
		const FMetaHumanAssemblyOutput* InAssemblyOutput)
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

	template<>
	bool TryAssignAsset<UGroomBindingAsset>(
		UActorComponent* InComponent,
		TObjectPtr<UGroomBindingAsset> FMetaHumanAssemblyOutput::* InAssemblyStructBindingMember,
		const FMetaHumanAssemblyOutput* InAssemblyOutput)
	{
		if (UGroomComponent* GroomComponent = Cast<UGroomComponent>(InComponent))
		{
			if (UGroomBindingAsset* GroomBinding = (InAssemblyOutput->*InAssemblyStructBindingMember))
			{
				if (UGroomAsset* GroomAsset = GroomBinding->GetGroom())
				{
					GroomComponent->SetBindingAsset(GroomBinding);
					GroomComponent->SetGroomAsset(GroomAsset);

					return true;
				}
			}
		}

		return false;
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
	if (!InCharacterInstance || !InCharacterInstance->AssemblyOutput.IsValid())
	{
		return false;
	}

	const FMetaHumanAssemblyOutput* AssemblyStruct = InCharacterInstance->AssemblyOutput.GetPtr<FMetaHumanAssemblyOutput>();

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
				TryAssignAsset<USkeletalMesh>(ActorComponent, &FMetaHumanAssemblyOutput::FaceMesh, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Body"))
			{
				BodyHandle = Handle;
				TryAssignAsset<USkeletalMesh>(ActorComponent, &FMetaHumanAssemblyOutput::BodyMesh, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Torso"))
			{
				TryAssignAsset<USkeletalMesh>(ActorComponent, &FMetaHumanAssemblyOutput::TopMesh, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Legs"))
			{
				TryAssignAsset<USkeletalMesh>(ActorComponent, &FMetaHumanAssemblyOutput::BottomMesh, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Feet"))
			{
				TryAssignAsset<USkeletalMesh>(ActorComponent, &FMetaHumanAssemblyOutput::ShoesMesh, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Hair"))
			{
				TryAssignAsset<UGroomBindingAsset>(ActorComponent, &FMetaHumanAssemblyOutput::HairGroomBinding, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Eyebrows"))
			{
				TryAssignAsset<UGroomBindingAsset>(ActorComponent, &FMetaHumanAssemblyOutput::EyebrowsGroomBinding, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Eyelashes"))
			{
				TryAssignAsset<UGroomBindingAsset>(ActorComponent, &FMetaHumanAssemblyOutput::EyelashesGroomBinding, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Mustache"))
			{
				TryAssignAsset<UGroomBindingAsset>(ActorComponent, &FMetaHumanAssemblyOutput::MustacheGroomBinding, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Beard"))
			{
				TryAssignAsset<UGroomBindingAsset>(ActorComponent, &FMetaHumanAssemblyOutput::BeardGroomBinding, AssemblyStruct);
			}
			else if (ComponentName == TEXT("Fuzz"))
			{
				TryAssignAsset<UGroomBindingAsset>(ActorComponent, &FMetaHumanAssemblyOutput::PeachfuzzGroomBinding, AssemblyStruct);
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
