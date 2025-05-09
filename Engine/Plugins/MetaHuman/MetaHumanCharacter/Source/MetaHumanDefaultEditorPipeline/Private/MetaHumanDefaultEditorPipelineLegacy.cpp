// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultEditorPipelineLegacy.h"

#include "Item/MetaHumanGroomPipeline.h"
#include "Item/MetaHumanSkeletalMeshPipeline.h"
#include "Item/MetaHumanOutfitPipeline.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPaletteEditorModule.h"
#include "MetaHumanDefaultPipelineLegacy.h"
#include "ProjectUtilities/MetaHumanProjectUtilities.h"
#include "Subsystem/MetaHumanCharacterBuild.h"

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

	template<typename TComponent, typename TAssemblyData>
	TArray<FSubobjectDataHandle> AssignComponents(
		UBlueprint* InBlueprint,
		const TArray<TAssemblyData>& InAssemblyData,
		const FSubobjectDataHandle& InParentComponentHandle,
		TFunction<void(const TAssemblyData&, TObjectPtr<TComponent>)> InUpdateFun)
	{
		TArray<FSubobjectDataHandle> Result;
		USubobjectDataSubsystem* SubobjectDataSubsystem = USubobjectDataSubsystem::Get();

		for (const TAssemblyData& CurrentAssemblyData : InAssemblyData)
		{
			FAddNewSubobjectParams Params;
			Params.ParentHandle = InParentComponentHandle;
			Params.NewClass = TComponent::StaticClass();
			Params.bConformTransformToParent = true;
			Params.BlueprintContext = InBlueprint;
			Params.bSkipMarkBlueprintModified = true;

			FText OutFailText;
			FSubobjectDataHandle NewComponentHandle = SubobjectDataSubsystem->AddNewSubobject(Params, OutFailText);

			bool bAddOk = false;

			if (NewComponentHandle.IsValid())
			{
				// Update components with assembly data
				if (TComponent* Component = const_cast<TComponent*>(NewComponentHandle.GetData()->GetObjectForBlueprint<TComponent>(InBlueprint)))
				{
					bAddOk = true;
					InUpdateFun(CurrentAssemblyData, Component);
					Result.Add(NewComponentHandle);
				}
			}

			if (!bAddOk)
			{
				FFormatNamedArguments FormatArguments;
				FormatArguments.Add(TEXT("ComponentType"), FText::FromString(TComponent::StaticClass()->GetName()));
				FormatArguments.Add(TEXT("ErrorMessage"), OutFailText);

				FText Message = FText::Format(
					LOCTEXT("AddBPComponentFail", "Unable to add {ComponentType} component, error: {ErrorMessage}"),
					FormatArguments);

				FMessageLog(UE::MetaHuman::MessageLogName).Error(Message)
					->AddToken(FUObjectToken::Create(InBlueprint));
			}
		}

		return Result;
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
				FMetaHumanCharacterEditorBuild::SetMetaHumanVersionMetadata(TargetBlueprint);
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
	
	// Root subobject handle is always the first one
	FSubobjectDataHandle RootHandle = SubobjectDataHandles[0];

	if (SubobjectDataHandles.IsEmpty())
	{
		return false;
	}

	// Get rid of the duplicate subobject handles (for some reason they're not filtered by default)
	SubobjectDataHandles = TSet(SubobjectDataHandles).Array();

	FSubobjectDataHandle BodyHandle = FSubobjectDataHandle::InvalidHandle;

	// Components to be removed
	TArray<FSubobjectDataHandle> OldComponentHandles;

	for (const FSubobjectDataHandle& Handle : SubobjectDataHandles)
	{
		if (UActorComponent* ActorComponent = const_cast<UActorComponent*>(Handle.GetData()->GetObjectForBlueprint<UActorComponent>(InBlueprint)))
		{
			UClass* ComponentClass = ActorComponent->GetClass();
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
			else if (ComponentClass->IsChildOf<UChaosClothComponent>()
				|| ComponentClass->IsChildOf<USkeletalMeshComponent>())
			{
				// All components that are not part of the blueprint template
				// will be deleted. As the pipeline reuses existing blueprint
				// if available, we want to prevent the code from accumulating
				// new components on each build run.
				OldComponentHandles.Add(Handle);
			}
		}
	}

	// Remove old components
	while (!OldComponentHandles.IsEmpty())
	{
		SubobjectDataSubsystem->DeleteSubobject(RootHandle, OldComponentHandles.Pop(), InBlueprint);
	}

	// Assign body components
	if (BodyHandle.IsValid())
	{
		USkeletalMeshComponent* BodyComponent = const_cast<USkeletalMeshComponent*>(static_cast<const USkeletalMeshComponent*>(BodyHandle.GetData()->GetObjectForBlueprint<UActorComponent>(InBlueprint)));

		if (!BodyComponent)
		{
			FMessageLog(UE::MetaHuman::MessageLogName).Error(LOCTEXT("BodyComponentInvalid", "Body component is expected to be skeletal mesh."))
				->AddToken(FUObjectToken::Create(InBlueprint));
			return false;
		}

		// Set up cloth components
		{
			TArray<FMetaHumanOutfitPipelineAssemblyOutput> OutfitAssetClothData;
			TArray<FMetaHumanOutfitPipelineAssemblyOutput> SkeletalMeshClothData;
			OutfitAssetClothData.Reserve(AssemblyStruct->ClothData.Num());
			SkeletalMeshClothData.Reserve(AssemblyStruct->ClothData.Num());
	
			for (const FMetaHumanOutfitPipelineAssemblyOutput& ClothData : AssemblyStruct->ClothData)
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

			AssignComponents<UChaosClothComponent, FMetaHumanOutfitPipelineAssemblyOutput>(
				InBlueprint,
				OutfitAssetClothData,
				BodyHandle,
				[](const FMetaHumanOutfitPipelineAssemblyOutput& AssemblyData, TObjectPtr<UChaosClothComponent> Component)
				{
					UMetaHumanOutfitPipeline::ApplyOutfitAssemblyOutputToClothComponent(AssemblyData, Component);
				});

			AssignComponents<USkeletalMeshComponent, FMetaHumanOutfitPipelineAssemblyOutput>(
				InBlueprint,
				SkeletalMeshClothData,
				BodyHandle,
				[](const FMetaHumanOutfitPipelineAssemblyOutput& AssemblyData, TObjectPtr<USkeletalMeshComponent> Component)
				{
					UMetaHumanOutfitPipeline::ApplyOutfitAssemblyOutputToMeshComponent(AssemblyData, Component, true);
				});
		}

		// Set up skeletal mesh components
		AssignComponents<USkeletalMeshComponent, FMetaHumanSkeletalMeshPipelineAssemblyOutput>(
			InBlueprint,
			AssemblyStruct->SkeletalMeshData,
			BodyHandle,
			[BodyComponent](const FMetaHumanSkeletalMeshPipelineAssemblyOutput& AssemblyData, TObjectPtr<USkeletalMeshComponent> Component)
			{
				UMetaHumanSkeletalMeshPipeline::ApplySkeletalMeshAssemblyOutputToSkeletalMeshComponent(
					AssemblyData,
					Component,
					BodyComponent);
			});
	}

	const FBPCompileRequest Request(InBlueprint, EBlueprintCompileOptions::None, nullptr);
	FBlueprintCompilationManager::CompileSynchronously(Request);

	InBlueprint->MarkPackageDirty();

	return true;
}

#undef LOCTEXT_NAMESPACE
