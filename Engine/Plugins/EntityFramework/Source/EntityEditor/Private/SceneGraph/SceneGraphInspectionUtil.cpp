// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraph/SceneGraphInspectionUtil.h"

#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelEntity.h"
#include "Logging/LogMacros.h"
#include "Templates/NonNullPointer.h"
#include "UObject/Package.h"
#include "VerseVM/VVMNames.h"

DEFINE_LOG_CATEGORY_STATIC(LogSceneGraphInspection, Log, All);

namespace UE::SceneGraphInspection
{
	void BeginCoverage(FSceneGraphCoverage& Coverage, FString Scope, TArray<FString> IncludedData)
	{
		Coverage.Status = ESceneGraphCoverageStatus::Complete;
		Coverage.Reasons.Reset();
		Coverage.Scope = MoveTemp(Scope);
		Coverage.IncludedData = MoveTemp(IncludedData);
	}

	void MarkIncomplete(FSceneGraphCoverage& Coverage, const FString& Reason)
	{
		Coverage.Status = ESceneGraphCoverageStatus::Partial;
		Coverage.Reasons.AddUnique(Reason);
	}

	void MarkUnavailable(FSceneGraphCoverage& Coverage, const TCHAR* Reason)
	{
		Coverage.Status = ESceneGraphCoverageStatus::Unavailable;
		Coverage.Reasons.AddUnique(Reason);
	}

	void MergeCoverage(FSceneGraphCoverage& Coverage, const FSceneGraphCoverage& Other)
	{
		for (const FString& Reason : Other.Reasons)
		{
			MarkIncomplete(Coverage, Reason);
		}
	}

	void IncludeOptionalData(FSceneGraphCoverage& Coverage, bool bProperties, bool bOverrides, bool bSubobjects)
	{
		if (bProperties)
		{
			Coverage.IncludedData.Add(TEXT("Properties"));
		}
		if (bOverrides)
		{
			Coverage.IncludedData.Add(TEXT("Overrides"));
		}
		if (bSubobjects)
		{
			Coverage.IncludedData.Add(TEXT("Subobjects"));
		}
	}

	void RaiseError(const FString& Message)
	{
		UE_LOGF(LogSceneGraphInspection, Error, "%ls", *Message);
		UKismetSystemLibrary::RaiseScriptError(Message);
	}

	FEntityInfo MakeEntityInfo(verse::entity* Entity)
	{
		FEntityInfo Info;
		Info.Entity = Entity;
		Info.DisplayName = ::Verse::Names::UEPropToVerseName(Entity->GetFName());
		Info.EntityClass = Entity->GetClass();
		return Info;
	}

	bool RequireGameThread(FSceneGraphCoverage& Coverage, const TCHAR* InToolName)
	{
		if (IsInGameThread())
		{
			return true;
		}
		MarkUnavailable(Coverage, TEXT("InvalidRequest"));
		RaiseError(FString::Printf(TEXT("%s requires the editor game thread."), InToolName));
		return false;
	}

	FString GetLevelPackageName(const FLevelRoot& LevelRoot)
	{
		return LevelRoot.Level ? GetNameSafe(LevelRoot.Level->GetPackage()) : GetNameSafe(LevelRoot.Root->GetPackage());
	}

	TArray<FLevelRoot> GatherLevelRoots(UWorld& World)
	{
		TArray<FLevelRoot> Roots;

		// GetLevels() includes the persistent level
		for (ULevel* Level : World.GetLevels())
		{
			if (IsValid(Level) == false)
			{
				continue;
			}

			// Read-only lookup, so a level with no Scene Graph does not get a level-entity actor created for it
			ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Level);
			if (IsValid(LevelEntityActor) == false)
			{
				continue;
			}

			// GetLevelEntity returns a TNotNull, so it cannot sit in a ternary against nullptr
			verse::entity* Root = LevelEntityActor->GetLevelEntity();
			if (IsValid(Root))
			{
				Roots.Add({ Level, Root });
			}
		}

		return Roots;
	}

	TArray<FLevelRoot> GatherEditorLevelRoots()
	{
		TArray<FLevelRoot> Roots;

		if (GEngine == nullptr)
		{
			return Roots;
		}

		for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
		{
			UWorld* World = WorldContext.World();
			if (IsValid(World) && World->WorldType == EWorldType::Editor)
			{
				Roots.Append(GatherLevelRoots(*World));
			}
		}

		return Roots;
	}

	void VisitEntitySubtree(verse::entity* InRoot, FSceneGraphCoverage& Coverage, TFunctionRef<void(verse::entity*)> Visitor)
	{
		TArray<verse::entity*> Pending = { InRoot };
		TSet<verse::entity*> Seen;
		TArray<TNonNullPtr<verse::entity>> Children;
		while (!Pending.IsEmpty())
		{
			verse::entity* Entity = Pending.Pop(EAllowShrinking::No);
			if (!IsValid(Entity) || Seen.Contains(Entity))
			{
				MarkIncomplete(Coverage, TEXT("InvalidOwnership"));
				break;
			}
			Seen.Add(Entity);
			if (Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				MarkIncomplete(Coverage, TEXT("NotFullyLoaded"));
				continue;
			}
			Visitor(Entity);
			Children.Reset();
			Entity->GetEntities(Children);
			for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
			{
				Pending.Push(Children[Index]);
			}
		}
	}

	void CountSubtree(verse::entity* InRoot, int32& OutEntities, int32& OutComponents, int32& OutInstanceRoots,
		TSet<const UEntityPrefab*>* OutDistinctPrefabs, FSceneGraphCoverage& Coverage)
	{
		TArray<TNonNullPtr<verse::component>> Components;
		VisitEntitySubtree(InRoot, Coverage, [&OutEntities, &OutComponents, &OutInstanceRoots, OutDistinctPrefabs, &Components](verse::entity* Entity)
		{
			++OutEntities;
			Components.Reset();
			Entity->GetComponents(Components);
			OutComponents += Components.Num();
			if (!Entity->HasAnyFlags(RF_ClassDefaultObject))
			{
				if (const UEntityPrefab* InstanceOf = Cast<UEntityPrefab>(Entity->GetClass()->ClassGeneratedBy))
				{
					++OutInstanceRoots;
					if (OutDistinctPrefabs)
					{
						OutDistinctPrefabs->Add(InstanceOf);
					}
				}
			}
		});
	}
}
