// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "LevelEntity.h"
#include "Misc/AutomationTest.h"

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
	, bPreviousIDOEnableCVar(PreviousIDOCvarValues[0])
	{
	}

	// ---- Shared members ----

	TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
	UWorld* World = nullptr;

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

	static constexpr int32 IDOEnableCVarCount = 4;
	static const TCHAR* IDOEnableCVarNames[IDOEnableCVarCount];

	bool PreviousIDOCvarValues[IDOEnableCVarCount] = {0};
	bool& bPreviousIDOEnableCVar;

	TArray<UObject*> CreatedPrefabs;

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
		FKismetEditorUtilities::CompileBlueprint(InPrefab, EBlueprintCompileOptions::SkipSave);
	}

	verse::entity* CreateEntity(const UEntityPrefab* InPrefab, const FName& Name) const
	{
		UE::SceneGraphUtil::FCreateEntityParams Params(World, InPrefab->GeneratedClass.Get());
		Params.SetEntityName(Name);
		return UE::SceneGraphUtil::CreateEntity(Params);
	}

	verse::entity* CreateEntity(const FName& Name) const
	{
		UE::SceneGraphUtil::FCreateEntityParams Params(World);
		Params.SetEntityName(Name);
		return UE::SceneGraphUtil::CreateEntity(Params);
	}

	void CreatePrefab(TObjectPtr<UEntityPrefab>& OutPrefab, verse::entity*& OutInstance, TNotNull<verse::entity*> Root, FString Name)
	{
		OutPrefab = nullptr;
		OutInstance = nullptr;

		FString PackageName;
		MakeGloballyUniqueTestAssetPathName(TEXT("/Game"), PackageName, Name);

		UEntityPrefab* Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(Name, PackageName);
		ENTITY_TEST_NOT_NULL(TEXT("Expecting prefab to be valid."), Prefab);

		verse::entity* LocalInstance = UE::SceneGraphUtil::CreatePrefabFromEntity(Root, Prefab);
		ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to be valid."), LocalInstance);

		OutPrefab = Prefab;
		OutInstance = LocalInstance;
	}

	void CreateSimplePrefab(TObjectPtr<UEntityPrefab>& OutPrefab, verse::entity*& OutInstance)
	{
		OutPrefab = nullptr;
		OutInstance = nullptr;

		verse::entity* Root = CreateEntity("Root");
		CreatePrefab(OutPrefab, OutInstance, Root, "SimplePrefab_");
	}

	// OuterRoot -> (Root)
	void CreateNestedPrefab(TObjectPtr<UEntityPrefab>& OutOuterPrefab, TObjectPtr<UEntityPrefab>& OutInnerPrefab)
	{
		OutOuterPrefab = nullptr;
		OutInnerPrefab = nullptr;

		verse::entity* LocalInnerInstance = nullptr;
		CreateSimplePrefab(OutInnerPrefab, LocalInnerInstance);

		verse::entity* OuterRoot = CreateEntity("OuterRoot");

		bool bAdded = UE::SceneGraphAPI::AddEntity(OuterRoot, LocalInnerInstance);
		ENTITY_TEST_TRUE(TEXT("Expecting entity to be parented successfully."), bAdded);

		verse::entity* LocalOuterInstance = nullptr;
		CreatePrefab(OutOuterPrefab, LocalOuterInstance, OuterRoot, "NestedPrefab_");

		CreatedPrefabs.Add(OutInnerPrefab);
		CreatedPrefabs.Add(OutOuterPrefab);
	}

	// DerivedRoot : (Root)
	void CreateInheritedPrefab(TObjectPtr<UEntityPrefab>& OutDerivedPrefab, TObjectPtr<UEntityPrefab>& OutBasePrefab)
	{
		OutDerivedPrefab = nullptr;
		OutBasePrefab = nullptr;

		verse::entity* LocalBaseInstance = nullptr;
		CreateSimplePrefab(OutBasePrefab, LocalBaseInstance);
		ENTITY_TEST_TRUE(TEXT("Expecting prefab class to be of entity base type."), OutBasePrefab->GeneratedClass->IsChildOf<verse::entity>());

		FString Name = "InheritedPrefab_";
		FString PackageName;
		MakeGloballyUniqueTestAssetPathName(TEXT("/Game"), PackageName, Name);
		OutDerivedPrefab = UE::SceneGraphUtil::CreatePrefabOfType(static_cast<TSubclassOf<verse::entity>>(OutBasePrefab->GeneratedClass), Name, PackageName);

		CreatedPrefabs.Add(OutBasePrefab);
		CreatedPrefabs.Add(OutDerivedPrefab);
	}

	static void MakeGloballyUniqueTestAssetPathName(const FString& Path, FString& PackageName, FString& Name)
	{
		Name = Name + FGuid::NewGuid().ToString(EGuidFormats::Short);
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

	// ---- Common spec setup ----

	// Sets up the outer world BeforeEach/AfterEach, IDO iteration Describe, and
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
