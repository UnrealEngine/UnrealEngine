// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UniversalEntityLocator.h"
#include "LevelEntity.h"
#include "EntityProxyActor.h"
#include "LevelEntity.h"
#include "EntitySequencer.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "UniversalObjectLocatorFragmentTypeHandle.h"
#include "UniversalObjectLocatorStringParams.h"
#include "UniversalObjectLocatorResolveParams.h"
#include "UniversalObjectLocatorInitializeParams.h"
#include "UniversalObjectLocatorInitializeResult.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UniversalEntityLocator)

namespace UE::MovieScene
{
	ENTITYSEQUENCER_API extern bool (*GIsEntitySequencerAccessible)();
}

namespace
{
	ALevelEntity* FindLevelEntityActorForLevel(const ULevel* InLevel)
	{
		if (!InLevel)
		{
			return nullptr;
		}

		const ULevel* TargetLevel = InLevel;
		if (TargetLevel->IsWorldPartitionRuntimeCell())
		{
			if (ULevelStreaming* LevelStreaming = ULevelStreaming::FindStreamingLevel(TargetLevel))
			{
				if (UWorld* StreamingWorld = LevelStreaming->GetStreamingWorld())
				{
					TargetLevel = StreamingWorld->PersistentLevel;
				}
			}
		}

		return ALevelEntity::GetLevelEntityActor(TargetLevel);
	}
}

UE::UniversalObjectLocator::TFragmentTypeHandle<FUniversalEntityLocator> FUniversalEntityLocator::FragmentType;

UE::UniversalObjectLocator::FResolveResult FUniversalEntityLocator::Resolve(const UE::UniversalObjectLocator::FResolveParams& Params) const
{
	using namespace UE::UniversalObjectLocator;

	if (UE::MovieScene::GIsEntitySequencerAccessible && UE::MovieScene::GIsEntitySequencerAccessible() == false)
	{
		return FResolveResultData();
	}

	if (!Params.Context)
	{
		return FResolveResultData();
	}

	verse::entity* ContextEntity = Cast<verse::entity>(Params.Context);

	// If we have a component, we address relative to its entity
	if (!ContextEntity)
	{
		if (verse::component* Component = Cast<verse::component>(Params.Context))
		{
			ContextEntity = Component->GetEntity();
		}
		else if (AActor* Actor = Cast<AActor>(Params.Context))
		{
			if (ALevelEntity* LevelEnityActor = FindLevelEntityActorForLevel(Actor->GetLevel()))
			{
				ContextEntity = LevelEnityActor->GetLevelEntity();
			}

		}
		else if (ULevel* Level = Cast<ULevel>(Params.Context))
		{
			if (ALevelEntity* LevelEnityActor = FindLevelEntityActorForLevel(Level))
			{
				ContextEntity = LevelEnityActor->GetLevelEntity();
			}
		}
		else if (UWorld* World = Params.Context->GetWorld())
		{
			if (ALevelEntity* LevelEnityActor = ALevelEntity::GetLevelEntityActor(World->PersistentLevel))
			{
				ContextEntity = LevelEnityActor->GetLevelEntity();
			}
		}
	}

	if (!ContextEntity)
	{
		return FResolveResult();
	}

	verse::entity* RootEntity = ContextEntity->GetRootEntity();

	// An empty path addresses the root entity itself
	if (RelativePath.IsEmpty())
	{
		return FResolveResultData(RootEntity);
	}

	UObject* Entity = nullptr;
	if (!RootEntity->ResolveSubobject(*RelativePath, Entity, false))
	{
		Entity = FindObject<UObject>(RootEntity, *RelativePath);
	}
	return FResolveResultData(Entity);
}

UE::UniversalObjectLocator::FInitializeResult FUniversalEntityLocator::Initialize(const UE::UniversalObjectLocator::FInitializeParams& InitializeParams)
{
	using namespace UE::UniversalObjectLocator;

	if (UE::MovieScene::GIsEntitySequencerAccessible && UE::MovieScene::GIsEntitySequencerAccessible() == false)
	{
		return FInitializeResult::Failure();
	}

	const verse::entity* TargetEntity  = InitializeParams.GetObjectAs<verse::entity>();
	const verse::entity* ContextEntity = Cast<verse::entity>(InitializeParams.Context);

	if (const AEntityProxyActor* Proxy = InitializeParams.GetObjectAs<AEntityProxyActor>())
	{
		TargetEntity = Cast<verse::entity>(Proxy->Entity);
	}

	if (!TargetEntity)
	{
		return FInitializeResult::Failure();
	}

	// If we have a component, we address relative to its entity
	// Context can be null when this fragment is added as the parent of a relative fragment (ie, the parent fragment of any relative locator)
	if (!ContextEntity && InitializeParams.Context)
	{
		if (const verse::component* Component = Cast<verse::component>(InitializeParams.Context))
		{
			ContextEntity = Component->GetEntity();
		}
		else if (const ULevel* Level = Cast<ULevel>(InitializeParams.Context))
		{
			ALevelEntity* LevelEnityActor = FindLevelEntityActorForLevel(Level);
			ContextEntity = LevelEnityActor ? (const verse::entity*)LevelEnityActor->GetLevelEntity() : nullptr;
		}
		else if (const UWorld* World = InitializeParams.Context->GetWorld())
		{
			ALevelEntity* LevelEnityActor = ALevelEntity::GetLevelEntityActor(World->PersistentLevel);
			ContextEntity = LevelEnityActor ? (const verse::entity*)LevelEnityActor->GetLevelEntity() : nullptr;
		}
	}

	if (!ContextEntity)
	{
		ContextEntity = TargetEntity;
	}

	const verse::entity* RootEntity = ContextEntity->GetRootEntity();

#if WITH_EDITORONLY_DATA
	FullPath = FSoftObjectPath(TargetEntity);
#endif
	// GetPathName returns "None" when the target is the root, so leave the path empty for that case
	RelativePath = TargetEntity != RootEntity ? TargetEntity->GetPathName(RootEntity) : FString();
	return FInitializeResult::Absolute();
}

void FUniversalEntityLocator::ToString(FStringBuilderBase& OutStringBuilder) const
{
	OutStringBuilder.Append(RelativePath);
}

UE::UniversalObjectLocator::FParseStringResult FUniversalEntityLocator::TryParseString(FStringView InString, const UE::UniversalObjectLocator::FParseStringParams& Params)
{
	if (UE::MovieScene::GIsEntitySequencerAccessible && UE::MovieScene::GIsEntitySequencerAccessible() == false)
	{
		FText ErrorText = NSLOCTEXT("EntitySequencer", "UnprivilegedEntityUOLAccess", "The current user does not have the appropriate privileges to use Scene Graph Entity locators.");
		UE_LOGF(LogEntitySequencer, Error, "%ls", *ErrorText.ToString());
		return UE::UniversalObjectLocator::FParseStringResult().Failure(ErrorText);
	}

	RelativePath = InString;
	return UE::UniversalObjectLocator::FParseStringResult().Success(InString.Len());
}

uint32 FUniversalEntityLocator::ComputePriority(const UObject* Object, const UObject* Context)
{
	if (UE::MovieScene::GIsEntitySequencerAccessible && UE::MovieScene::GIsEntitySequencerAccessible() == false)
	{
		return 0;
	}

	if (Object && (Object->IsA<verse::entity>() || Object->IsA<AEntityProxyActor>()))
	{
		return 10000;
	}
	return 0;
}

void FUniversalEntityLocator::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading() && UE::MovieScene::GIsEntitySequencerAccessible && UE::MovieScene::GIsEntitySequencerAccessible() == false)
	{
		UE_LOGF(LogEntitySequencer, Error, "Unable to serialize Scene Graph Component UOL Fragment without the necessary privilages.");
		*this = FUniversalEntityLocator();
	}
}
