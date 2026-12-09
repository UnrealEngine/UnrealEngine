// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraph/Scripting/SceneGraphScriptingArchetypes.h"

#include "Component.h"
#include "Entity.h"
#include "Kismet/KismetSystemLibrary.h"
#include "SceneGraph/Scripting/SceneGraphScripting.h"
#include "SceneGraph/Scripting/SceneGraphScriptingOverrides.h"
#include "Templates/NonNullPointer.h"
#include "TransformEntityComponent.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectHash.h"

namespace UE::SceneGraphScripting
{
	int32 FArchetypeGraphBuilder::Intern(UObject* Object)
	{
		if (const int32* Existing = ObjectIds.Find(Object))
		{
			return *Existing;
		}
		// Records added before this builder keep their links; the snapshot only has to cover the ids this builder hands out.
		if (Archetypes.Num() < Report.Objects.Num())
		{
			Archetypes.SetNumZeroed(Report.Objects.Num());
		}
		if (MaxObjects >= 0 && Report.Objects.Num() >= MaxObjects)
		{
			bObjectLimitReached = true;
			Report.bTruncated = true;
			return INDEX_NONE;
		}
		const int32 Id = Report.Objects.Num();
		ObjectIds.Add(Object, Id);
		FSceneGraphArchetypeObject& Record = Report.Objects.AddDefaulted_GetRef();
		Record.Id = Id;
		Record.Object = Object;
		Record.ObjectClass = Object->GetClass();
		Record.OuterPath = GetPathNameSafe(Object->GetOuter());
		Record.bIsClassDefaultObject = Object->HasAnyFlags(RF_ClassDefaultObject);
		Record.bIsArchetypeObject = Object->HasAnyFlags(RF_ArchetypeObject);
		Record.ClassDefaultObject = Object->GetClass()->GetDefaultObject(false);
		Record.ClassPrefab = GetGeneratingPrefab(Object->GetClass());
		// Searched through the helper rather than by walking a copy of Object in place: the null test that walk needs
		// makes the static analyzer treat Object itself as possibly null (C28182) for the rest of this function.
		if (UObject* OwningDefaultObject = FindOwningClassDefaultObject(Object))
		{
			Record.OwningClassDefaultObject = OwningDefaultObject;
			if (OwningDefaultObject != Object)
			{
				Record.PathWithinOwningClassDefaultObject = Object->GetPathName(OwningDefaultObject);
			}
			Record.OwningPrefab = GetGeneratingPrefab(OwningDefaultObject->GetClass());
		}
		// GetOutermostObject is null for a package, which has no outer package to differ from.
		const UObject* OutermostObject = Object->GetOutermostObject();
		const UPackage* StoragePackage = Object->GetPackage();
		const UPackage* OuterPackage = OutermostObject ? OutermostObject->GetPackage() : StoragePackage;
		Record.OuterPackageName = GetNameSafe(OuterPackage);
		Record.StoragePackageName = GetNameSafe(StoragePackage);
		Record.bInExternalPackage = StoragePackage != OuterPackage;
		Record.bIsTopObjectOfExternalPackage = Object->IsPackageExternal();
		Record.bStoragePackageDirty = StoragePackage && StoragePackage->IsDirty();
		Record.bNeedsLoad = Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad);
		UObject* Archetype = nullptr;
		if (!Record.bNeedsLoad)
		{
			if (verse::entity* Entity = Cast<verse::entity>(Object))
			{
				Record.ParentEntity = Entity->GetParentNative();
			}
			Archetype = Object->GetArchetype();
			Record.Archetype = Archetype;
			FOverridableManager* Manager = FOverridableManager::TryGet();
			Record.bOverrideTrackingEnabled = Manager && Manager->IsEnabled(Object);
			DescribeOverrides(Object, Record.OverriddenState, Record.Overrides);
			Record.NumOverriddenProperties = CountLeafOverrides(Record.Overrides);
			Record.NumPlacementOverrides = CountPlacementOverrides(Object, Record.Overrides);
			Record.bIsTransformComponent = Object->IsA<verse::transform_component>();
			Record.ReferencedAsset = FSoftObjectPath(DescribeReferencedAsset(Object));
			Record.RootOverrideOperation = GetRootOverrideOperation(Object);
			if (bIncludeProperties)
			{
				DescribeProperties(Object, UObject::StaticClass(), Record.Properties);
			}
			if (!bIncludeOverrides)
			{
				Record.Overrides.Reset();
			}
		}
		else
		{
			Record.OverriddenState = TEXT("NotInspected");
		}
		Archetypes.Add(Archetype);
		return Id;
	}

	void FArchetypeGraphBuilder::AddSource(UObject* Object, UBaseEntity* Entity, ESceneGraphArchetypeSourceRole Role)
	{
		if (SourceObjects.Contains(Object) || bObjectLimitReached)
		{
			return;
		}
		SourceObjects.Add(Object);
		FSceneGraphArchetypeSource& Source = Report.Sources.AddDefaulted_GetRef();
		Source.Object = Object;
		Source.Entity = Entity;
		Source.Role = Role;
		TSet<UObject*> Seen;
		UObject* Current = Object;
		while (Current)
		{
			if (!IsValid(Current))
			{
				Source.ChainEnd = ESceneGraphArchetypeChainEnd::InvalidObject;
				Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidObject);
				break;
			}
			if (Seen.Contains(Current))
			{
				Source.ChainEnd = ESceneGraphArchetypeChainEnd::Cycle;
				Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::ArchetypeCycle);
				break;
			}
			if (Source.Chain.Num() >= MaxChainDepth)
			{
				Source.ChainEnd = ESceneGraphArchetypeChainEnd::MaxChainDepth;
				Report.bTruncated = true;
				break;
			}
			const int32 Id = Intern(Current);
			if (Id == INDEX_NONE)
			{
				Source.ChainEnd = ESceneGraphArchetypeChainEnd::MaxObjects;
				break;
			}
			Seen.Add(Current);
			Source.Chain.Add(Id);
			++Report.Objects[Id].NumSourceChains;
			if (Report.Objects[Id].bNeedsLoad)
			{
				Source.ChainEnd = ESceneGraphArchetypeChainEnd::NotFullyLoaded;
				Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
				break;
			}
			Current = Archetypes[Id];
		}
		if (Source.ChainEnd != ESceneGraphArchetypeChainEnd::NoArchetype)
		{
			++Report.NumIncompleteChains;
		}
	}

	void FArchetypeGraphBuilder::Finish()
	{
		for (int32 Id = 0; Id < Archetypes.Num(); ++Id)
		{
			if (const int32* ArchetypeId = ObjectIds.Find(Archetypes[Id]))
			{
				Report.Objects[Id].ArchetypeId = *ArchetypeId;
			}
		}
	}

	void BuildArchetypeGraph(const TArray<verse::entity*>& Roots, FSceneGraphArchetypeReport& Report, int32 MaxEntities, int32 MaxObjects,
		int32 MaxChainDepth, bool bIncludeComponents, bool bIncludeSubobjects, bool bIncludeOverrides, bool bIncludeProperties)
	{
		// Popped from the end, so sorted descending to visit the roots in path order
		TArray<verse::entity*> Pending = Roots;
		Pending.Sort([](const verse::entity& A, const verse::entity& B) { return A.GetPathName() > B.GetPathName(); });
		if (MaxEntities == 0 || MaxObjects == 0)
		{
			Report.bTruncated = !Pending.IsEmpty();
			return;
		}
		FArchetypeGraphBuilder Builder{ Report, MaxObjects, MaxChainDepth, bIncludeOverrides, bIncludeProperties };
		TSet<verse::entity*> Seen;
		TArray<TNonNullPtr<verse::entity>> Children;
		TArray<TNonNullPtr<verse::component>> Components;
		while (!Pending.IsEmpty() && !Builder.bObjectLimitReached)
		{
			if (MaxEntities >= 0 && Report.NumEntitiesVisited >= MaxEntities)
			{
				Report.bTruncated = true;
				break;
			}
			verse::entity* Entity = Pending.Pop(EAllowShrinking::No);
			if (!IsValid(Entity) || Seen.Contains(Entity))
			{
				Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidOwnership);
				break;
			}
			Seen.Add(Entity);
			++Report.NumEntitiesVisited;
			Builder.AddSource(Entity, Entity, ESceneGraphArchetypeSourceRole::Entity);
			// The source records the entity as NotFullyLoaded; what hangs off it cannot be read either.
			if (Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				continue;
			}
			if (bIncludeComponents)
			{
				Components.Reset();
				Entity->GetComponents(Components);
				for (const TNonNullPtr<verse::component>& Component : Components)
				{
					Builder.AddSource(Component, Entity, ESceneGraphArchetypeSourceRole::Component);
					if (Builder.bObjectLimitReached)
					{
						break;
					}
				}
			}
			if (bIncludeSubobjects)
			{
				// Direct outers, iteratively. Child entities are not entered here: they are sources of their own, under
				// the entity cap. Components can own further subobjects.
				TArray<UObject*> Owners = { Entity };
				while (!Owners.IsEmpty() && !Builder.bObjectLimitReached)
				{
					UObject* Owner = Owners.Pop(EAllowShrinking::No);
					TArray<UObject*> Owned;
					GetObjectsWithOuter(Owner, Owned, EGetObjectsFlags::None);
					Owned.Sort([](const UObject& A, const UObject& B) { return A.GetPathName() < B.GetPathName(); });
					for (UObject* Object : Owned)
					{
						if (!IsValid(Object))
						{
							Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidObject);
							continue;
						}
						if (Object->IsA<verse::entity>())
						{
							continue;
						}
						if (!Object->IsA<verse::component>())
						{
							Builder.AddSource(Object, Entity, ESceneGraphArchetypeSourceRole::Subobject);
						}
						if (!Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
						{
							Owners.Push(Object);
						}
						else
						{
							Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
						}
						if (Builder.bObjectLimitReached)
						{
							break;
						}
					}
				}
			}
			Children.Reset();
			Entity->GetEntities(Children);
			for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
			{
				Pending.Push(Children[Index]);
			}
		}
		Builder.Finish();
	}

	bool ValidateMaxChainDepth(int32 MaxChainDepth)
	{
		if (MaxChainDepth < 1)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("MaxChainDepth must be positive: it counts the object itself."));
			return false;
		}
		return true;
	}
}
