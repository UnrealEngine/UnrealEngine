// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PrefabTestBase.h"

#include "Misc/AutomationTestCVarState.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "PrefabTests"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

// Single shared bitmask CVar for all prefab test suites.
// Bit 0 = Package, Bit 1 = Cut&Paste, Bit 2 = PIEDuplicate, Bit 3 = DuplicateAndSave, Bit 4 = Ness.
static int32 GDisabledPrefabTestSerializationTests = 0;
static FAutoConsoleVariableRef CVarDisabledPrefabTestSerializationMethods(
	TEXT("EntityTest.PrefabTests.DisabledSerializationMethods"),
	GDisabledPrefabTestSerializationTests,
	TEXT("Bitmask of save/load iterations to skip in all prefab tests. Bit 0 = Package  Bit 1 = Cut&Paste  Bit 2 = PIEDuplicate  Bit 3 = DuplicateAndSave  Bit 4 = Ness"),
	ECVF_Default
);
// Backward-compatible alias — setting this also controls all prefab tests.
static FAutoConsoleVariableRef CVarDisabledPrefabTestSerializationMethods_TagComponentCompat(
	TEXT("EntityTest.TagComponentOverridableSerialization.DisabledSerializationMethods"),
	GDisabledPrefabTestSerializationTests,
	TEXT("Deprecated alias for EntityTest.PrefabTests.DisabledSerializationMethods — kept for backward compatibility."),
	ECVF_Default
);

namespace FPrefabTests
{

// CVar names driven by the IDO test iterations.
static const TCHAR* IDOEnableCVarName = TEXT("IDO.Enable");
static const TCHAR* IDOEnableOnEveryObjectCVarName = TEXT("IDO.EnableOnEveryObject");
static const TCHAR* IDOImpersonationEnableOnSaveCVarName = TEXT("IDO.Impersonation.EnableOnSave");
static const TCHAR* IDOEnableForNonPlaceholderTypesCVarName = TEXT("IDO.EnableIDOsForNonPlaceholderTypes");

// Console priority: the preflight environment console-sets these CVars (e.g. to disable IDOs),
// and any lower-priority Set would be silently ignored.
static FSharedCVarTestState GIDOCVarState(ECVF_SetByConsole);

void FPrefabTestsBaseFixture::DefineCommonSetup(const FString& SuiteName, TFunction<void()> InnerTests)
{
	Describe(SuiteName, [this, InnerTests]()
	{
		BeforeEach([this]()
		{
			GCObject = MakeUnique<FPrefabTestsGCObject>(this);
		});

		AfterEach([this]()
		{
			OuterInstance = nullptr;
			InnerInstance = nullptr;
			DerivedInstance = nullptr;
			BaseInstance = nullptr;

			Instance = nullptr;
			ReloadedInstance = nullptr;
			ReloadedInstance2 = nullptr;

			FEntitySerializationTestHelpers::PIEDuplicatedObject = nullptr;

			QueuePrefabForDelete(OuterPrefab);
			QueuePrefabForDelete(InnerPrefab);
			QueuePrefabForDelete(DerivedPrefab);
			QueuePrefabForDelete(BasePrefab);
			for (UObject* CreatedPrefab : CreatedPrefabs)
			{
				QueuePrefabForDelete(CreatedPrefab);
			}
			CreatedPrefabs.Empty();

			OuterPrefab = nullptr;
			InnerPrefab = nullptr;
			DerivedPrefab = nullptr;
			BasePrefab = nullptr;

			GCObject->AddReferencedObjectsOrConfirmNull(nullptr);
			GCObject.Reset();

			// One collection per test replaces the ones the Blueprint compiles skip, see MutatePrefab.
			// Collecting less often is slower: every compile reinstances, which scans all objects, garbage included.
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

			if (PendingPrefabDeletes.Num() >= MaxPendingPrefabDeletes)
			{
				FlushPendingPrefabDeletes();
			}
		});

		Describe(
			{
				"IDO_Disabled",
				"IDO_Enabled",
			}, [this, InnerTests](int32 IDOIteration)
		{
			// No AfterEach counterpart: GIDOCVarState restores the ambient values on its own when a
			// test outside these fixtures starts or the test session ends, so consecutive tests of
			// the same iteration don't toggle the CVars (and their expensive change delegates) at all.
			BeforeEach([this, IDOIteration]()
			{
				switch (IDOIteration)
				{
					case 0:
						// IDO.Enable off; previously forced companions return to their ambient values.
						GIDOCVarState.Reconcile(*this, { { IDOEnableCVarName, false } });
						break;
					case 1:
						GIDOCVarState.Reconcile(*this, {
							{ IDOEnableCVarName, true },
							{ IDOEnableOnEveryObjectCVarName, true },
							{ IDOImpersonationEnableOnSaveCVarName, true },
							{ IDOEnableForNonPlaceholderTypesCVarName, true },
						});
						break;
					default:
						checkf(false, TEXT("IDO iteration not supported"));
						break;
				}
			});

			Describe(
				{
					"Package",
					"Cut&Paste",
					"PIEDuplicate",
					"DuplicateAndSave",
#if ENTITY_SERIALIZATION_TEST_ENABLE_NESS
					"Ness",
#endif
				}, [this, InnerTests](int32 Iteration)
			{
				if (GDisabledPrefabTestSerializationTests & (1 << Iteration))
				{
					return;
				}

				// Flushing here keeps a delete batch within its pass and covers the last pass of the run.
				AfterAll([this]()
				{
					FlushPendingPrefabDeletes();
				});

				BeforeEach([this, Iteration]()
				{
					switch (Iteration)
					{
						case 0:
							SaveFunc = &FEntitySerializationTestHelpers::SaveObjectToPackage;
							LoadFunc = &FEntitySerializationTestHelpers::LoadObjectFromPackage;
							break;
						case 1:
							SaveFunc = &FEntitySerializationTestHelpers::SaveObjectToT3DString;
							LoadFunc = &FEntitySerializationTestHelpers::LoadObjectFromT3DString;
							break;
						case 2:
							SaveFunc = &FEntitySerializationTestHelpers::SaveObjectForPIEDuplication;
							LoadFunc = &FEntitySerializationTestHelpers::LoadObjectForPIEDuplication;
							break;
						case 3:
							SaveFunc = &FEntitySerializationTestHelpers::SaveObjectWithNormalDuplication;
							LoadFunc = &FEntitySerializationTestHelpers::LoadObjectFromNormalDuplication;
							break;
#if ENTITY_SERIALIZATION_TEST_ENABLE_NESS
						case 4:
							SaveFunc = &FEntitySerializationTestHelpers::SaveObjectToNessPackage;
							LoadFunc = &FEntitySerializationTestHelpers::LoadObjectFromNessPackage;
							break;
#endif
					}
				});

				InnerTests();
			});
		});
	});
}

} // namespace FPrefabTests

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR

#undef LOCTEXT_NAMESPACE
