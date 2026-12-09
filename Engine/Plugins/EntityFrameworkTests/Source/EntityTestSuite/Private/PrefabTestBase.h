// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"
#include "SceneGraphUtil.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

#include "EntitySerializationTestHelpers.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "ObjectTools.h"

namespace FPrefabTests
{

class FPrefabTestsBaseFixture : public FAutomationSpecBase
{
public:
	explicit FPrefabTestsBaseFixture(const FString& InName)
	: FAutomationSpecBase(InName, false)
	{
	}

	// ---- Shared members ----

	TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
	UWorld* World = nullptr;

	// Outer of the entities the tests create, see GetInstancePackage.
	TObjectPtr<UPackage> InstancePackage = nullptr;

	TObjectPtr<UEntityPrefab> OuterPrefab = nullptr;
	TObjectPtr<UEntityPrefab> InnerPrefab = nullptr;
	TObjectPtr<verse::entity> OuterInstance = nullptr;
	TObjectPtr<verse::entity> InnerInstance = nullptr;

	TObjectPtr<UEntityPrefab> DerivedPrefab = nullptr;
	TObjectPtr<UEntityPrefab> BasePrefab = nullptr;
	TObjectPtr<verse::entity> DerivedInstance = nullptr;
	TObjectPtr<verse::entity> BaseInstance = nullptr;

	TObjectPtr<verse::entity> Instance = nullptr;
	TObjectPtr<verse::entity> ReloadedInstance = nullptr;
	TObjectPtr<verse::entity> ReloadedInstance2 = nullptr;
	FString (*SaveFunc)(UObject&) = nullptr;
	UObject* (*LoadFunc)(const FString&, const FString&) = nullptr;

	TArray<UObject*> CreatedPrefabs;

	// Prefabs waiting for a batched ObjectTools::ForceDeleteObjects, see FlushPendingPrefabDeletes.
	TArray<TStrongObjectPtr<UObject>> PendingPrefabDeletes;
	static constexpr int32 MaxPendingPrefabDeletes = 20;

	// ---- GC object ----

	struct FPrefabTestsGCObject : public FGCObject
	{
		explicit FPrefabTestsGCObject(FPrefabTestsBaseFixture* InTest)
		: Test(InTest)
		{}

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			AddReferencedObjectsOrConfirmNull(&Collector);
		}

		virtual FString GetReferencerName() const override
		{
			return TEXT("PrefabTests");
		}

		void AddReferencedObjectsOrConfirmNull(FReferenceCollector* Collector)
		{
			auto AddOrConfirmNull = [this, Collector](auto& Object)
			{
				if (Collector)
				{
					Collector->AddReferencedObject(Object);
				}
				else
				{
					check(Object == nullptr);
				}
			};

			AddOrConfirmNull(Test->OuterPrefab);
			AddOrConfirmNull(Test->InnerPrefab);
			AddOrConfirmNull(Test->OuterInstance);
			AddOrConfirmNull(Test->InnerInstance);

			AddOrConfirmNull(Test->DerivedPrefab);
			AddOrConfirmNull(Test->BasePrefab);
			AddOrConfirmNull(Test->DerivedInstance);
			AddOrConfirmNull(Test->BaseInstance);

			AddOrConfirmNull(Test->Instance);
			AddOrConfirmNull(Test->ReloadedInstance);
			AddOrConfirmNull(Test->ReloadedInstance2);
			AddOrConfirmNull(FEntitySerializationTestHelpers::PIEDuplicatedObject);

			// The instance package belongs to the fixture helpers rather than to a test,
			// so release it here instead of expecting every fixture to null it.
			if (Collector)
			{
				Collector->AddReferencedObject(Test->InstancePackage);
			}
			else
			{
				Test->InstancePackage = nullptr;
			}
		}

		FPrefabTestsBaseFixture* Test = nullptr;
	};

	TUniquePtr<FPrefabTestsGCObject> GCObject;
	friend struct FPrefabTestsGCObject;

	// ---- Shared helper methods ----

	template<typename FunctionType>
	static void MutatePrefab(UEntityPrefab* InPrefab, FunctionType&& Function)
	{
		verse::entity* CDO = InPrefab->GeneratedClass->GetDefaultObject<verse::entity>();
		Function(CDO);
		// Each fixture collects garbage in its AfterEach instead of after every compile.
		FKismetEditorUtilities::CompileBlueprint(InPrefab, EBlueprintCompileOptions::SkipSave | EBlueprintCompileOptions::SkipGarbageCollection);
	}

	// These tests exercise prefab override serialization, not level workflows, so their entities never join a scene.
	// Instances live in this transient package and prefabs are composed on their class default object instead,
	// which spares an editor world for every test.
	UPackage* GetInstancePackage()
	{
		if (!InstancePackage)
		{
			static int32 Counter = 0;
			InstancePackage = CreatePackage(*FString::Printf(TEXT("/Temp/PrefabTests/Instances_%d"), Counter++));
			InstancePackage->SetFlags(RF_Transient);
		}
		return InstancePackage;
	}

	verse::entity* CreateEntity(const UEntityPrefab* InPrefab, const FName& Name)
	{
		// Same flags a level entity gets from ALevelEntity::CreateEntityInternal.
		return NewObject<verse::entity>(GetInstancePackage(), InPrefab->GeneratedClass.Get(), Name, RF_Transactional);
	}

	verse::entity* CreateEntity(const FName& Name)
	{
		return NewObject<verse::entity>(GetInstancePackage(), verse::entity::StaticClass(), Name, RF_Transactional);
	}

	void CreateSimplePrefab(TObjectPtr<UEntityPrefab>& OutPrefab, verse::entity*& OutInstance)
	{
		OutPrefab = nullptr;
		OutInstance = nullptr;

		FString Name = TEXT("SimplePrefab_");
		FString PackageName;
		MakeGloballyUniqueTestAssetPathName(TEXT("/Game"), PackageName, Name);

		UEntityPrefab* Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(Name, PackageName);
		ENTITY_TEST_NOT_NULL(TEXT("Expecting prefab to be valid."), Prefab);
		if (!Prefab)
		{
			return;
		}

		OutPrefab = Prefab;
		OutInstance = CreateEntity(Prefab, FName(*Name));
	}

	// Outer prefab whose class default object owns an instance of the inner prefab.
	void CreateNestedPrefab(TObjectPtr<UEntityPrefab>& OutOuterPrefab, TObjectPtr<UEntityPrefab>& OutInnerPrefab)
	{
		OutOuterPrefab = nullptr;
		OutInnerPrefab = nullptr;

		verse::entity* LocalInnerInstance = nullptr;
		CreateSimplePrefab(OutInnerPrefab, LocalInnerInstance);
		if (!OutInnerPrefab)
		{
			return;
		}

		FString Name = TEXT("NestedPrefab_");
		FString PackageName;
		MakeGloballyUniqueTestAssetPathName(TEXT("/Game"), PackageName, Name);

		UEntityPrefab* LocalOuterPrefab = UE::SceneGraphUtil::CreateEmptyPrefab(Name, PackageName);
		ENTITY_TEST_NOT_NULL(TEXT("Expecting prefab to be valid."), LocalOuterPrefab);
		if (!LocalOuterPrefab)
		{
			return;
		}

		MutatePrefab(LocalOuterPrefab, [InnerClass = OutInnerPrefab->GeneratedClass.Get(), InnerName = OutInnerPrefab->GetFName()](verse::entity* CDO)
		{
			verse::entity* InnerArchetype = NewObject<verse::entity>(CDO, InnerClass, InnerName, RF_Transactional | RF_Public | RF_ArchetypeObject);
			verifyf(UE::SceneGraphAPI::AddEntity(CDO, InnerArchetype), TEXT("Expecting the inner prefab instance to be added to the outer prefab"));
		});

		OutOuterPrefab = LocalOuterPrefab;

		CreatedPrefabs.Add(OutInnerPrefab);
		CreatedPrefabs.Add(OutOuterPrefab);
	}

	// Derived prefab whose parent class is the base prefab class.
	void CreateInheritedPrefab(TObjectPtr<UEntityPrefab>& OutDerivedPrefab, TObjectPtr<UEntityPrefab>& OutBasePrefab)
	{
		OutDerivedPrefab = nullptr;
		OutBasePrefab = nullptr;

		verse::entity* LocalBaseInstance = nullptr;
		CreateSimplePrefab(OutBasePrefab, LocalBaseInstance);
		if (!OutBasePrefab)
		{
			return;
		}
		ENTITY_TEST_TRUE(TEXT("Expecting prefab class to be of entity base type."), OutBasePrefab->GeneratedClass->IsChildOf<verse::entity>());

		FString Name = TEXT("InheritedPrefab_");
		FString PackageName;
		MakeGloballyUniqueTestAssetPathName(TEXT("/Game"), PackageName, Name);
		OutDerivedPrefab = UE::SceneGraphUtil::CreatePrefabOfType(static_cast<TSubclassOf<verse::entity>>(OutBasePrefab->GeneratedClass), Name, PackageName);

		CreatedPrefabs.Add(OutBasePrefab);
		CreatedPrefabs.Add(OutDerivedPrefab);
	}

	static void MakeGloballyUniqueTestAssetPathName(const FString& Path, FString& PackageName, FString& Name)
	{
		Name = Name + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		PackageName = Path / Name;
	}

	static FORCEINLINE void AddPropertyToEditChain(FEditPropertyChain& Chain, FProperty* Property)
	{
		checkf(Property, TEXT("Expecting a valid property"));
		Chain.AddTail(Property);
		if (!Chain.GetActiveMemberNode())
		{
			verifyf(Chain.SetActiveMemberPropertyNode(Property), TEXT("Expecting the property to be in the chain already"));
		}
	}

	// ---- Prefab deletion ----

	// ObjectTools::ForceDeleteObjects pays reference scans and collections per call, so prefabs are deleted in batches.
	void QueuePrefabForDelete(UObject* Prefab)
	{
		if (Prefab && !PendingPrefabDeletes.ContainsByPredicate([Prefab](const TStrongObjectPtr<UObject>& Pending) { return Pending.Get() == Prefab; }))
		{
			PendingPrefabDeletes.Emplace(Prefab);
		}
	}

	void FlushPendingPrefabDeletes()
	{
		if (PendingPrefabDeletes.IsEmpty())
		{
			return;
		}

		TArray<UObject*> PrefabsToDelete;
		PrefabsToDelete.Reserve(PendingPrefabDeletes.Num());
		for (const TStrongObjectPtr<UObject>& Pending : PendingPrefabDeletes)
		{
			if (UObject* Prefab = Pending.Get())
			{
				PrefabsToDelete.Add(Prefab);
			}
		}
		// The strong pointers count as referencers to ObjectTools::ForceDeleteObjects, so release them before the call.
		PendingPrefabDeletes.Empty();

		ObjectTools::ForceDeleteObjects(PrefabsToDelete, false);
	}

	// ---- Common spec setup ----

	// Sets up the outer BeforeEach/AfterEach, IDO iteration Describe, and
	// serialization method Describe, then calls InnerTests at the innermost level.
	// Each derived fixture calls this from its Define() with its own test body.
	// Use EntityTest.PrefabTests.DisabledSerializationMethods to disable specific iterations.
	void DefineCommonSetup(const FString& SuiteName, TFunction<void()> InnerTests);

protected:
	virtual FString GetBeautifiedTestName() const override { return TEXT("SceneGraph.Prefabs"); }
};

} // namespace FPrefabTests


// Derives a spec class from a custom base instead of FAutomationSpecBase directly.
// Pretty name and source file/line are inherited or overridable in the class body.
// Close with END_DEFINE_DERIVED_SPEC(TClass).
#define BEGIN_DEFINE_DERIVED_SPEC(TClass, TBaseClass, TFlags) \
	class TClass : public TBaseClass \
	{ \
	public: \
		TClass(const FString& InName) \
		: TBaseClass(InName) \
		{ \
			static_assert(!!((TFlags) & EAutomationTestFlags_ApplicationContextMask), "AutomationTest has no application flag. It shouldn't run. See AutomationTest.h."); \
		} \
		virtual EAutomationTestFlags GetTestFlags() const override { return (TFlags); } \
		using TBaseClass::GetTestSourceFileName; \
		virtual FString GetTestSourceFileName() const override { return TEXT(__FILE__); } \
		using TBaseClass::GetTestSourceFileLine; \
		virtual int32 GetTestSourceFileLine() const override { return __LINE__; } \
	protected: \
		virtual void Define() override;

#define END_DEFINE_DERIVED_SPEC(TClass) \
	}; \
	namespace \
	{ \
		TClass TClass##AutomationSpecInstance(TEXT(#TClass)); \
	}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
