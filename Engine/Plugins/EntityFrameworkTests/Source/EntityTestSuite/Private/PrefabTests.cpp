// Copyright Epic Games, Inc. All Rights Reserved.

#include "PrefabTestBase.h"

#define LOCTEXT_NAMESPACE "PrefabTests"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

// Single shared bitmask CVar for all prefab test suites.
// Bit 0 = Package, Bit 1 = Cut&Paste, Bit 2 = PIEDuplicate, Bit 3 = DuplicateAndSave.
static int32 GDisabledPrefabTestSerializationTests = 0;
static FAutoConsoleVariableRef CVarDisabledPrefabTestSerializationMethods(
	TEXT("EntityTest.PrefabTests.DisabledSerializationMethods"),
	GDisabledPrefabTestSerializationTests,
	TEXT("Bitmask of save/load iterations to skip in all prefab tests. Bit 0 = Package  Bit 1 = Cut&Paste  Bit 2 = PIEDuplicate  Bit 3 = DuplicateAndSave"),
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

const TCHAR* FPrefabTestsBaseFixture::IDOEnableCVarNames[FPrefabTestsBaseFixture::IDOEnableCVarCount] = {
	TEXT("IDO.Enable"),
	TEXT("IDO.EnableOnEveryObject"),
	TEXT("IDO.Impersonation.EnableOnSave"),
	TEXT("IDO.EnableIDOsForNonPlaceholderTypes"),
};

void FPrefabTestsBaseFixture::DefineCommonSetup(const FString& SuiteName, TFunction<void()> InnerTests)
{
	Describe(SuiteName, [this, InnerTests]()
	{
		BeforeEach([this]()
		{
			GCObject = MakeUnique<FPrefabTestsGCObject>(this);

			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			World = TestContext->TestWorld;
		});

		AfterEach([this]()
		{
			World = nullptr;
			TestContext.Reset();

			OuterPrefab = nullptr;
			InnerPrefab = nullptr;
			OuterInstance = nullptr;
			InnerInstance = nullptr;

			DerivedPrefab = nullptr;
			BasePrefab = nullptr;
			DerivedInstance = nullptr;
			BaseInstance = nullptr;

			Instance = nullptr;
			ReloadedInstance = nullptr;
			ReloadedInstance2 = nullptr;

			FEntitySerializationTestHelpers::PIEDuplicatedObject = nullptr;

			GCObject->AddReferencedObjectsOrConfirmNull(nullptr);
			GCObject.Reset();

			ObjectTools::ForceDeleteObjects(CreatedPrefabs, false);
			CreatedPrefabs.Empty();
		});

		Describe(
			{
				"IDO_Disabled",
				"IDO_Enabled",
			}, [this, InnerTests](int32 IDOIteration)
		{
			BeforeEach([this, IDOIteration]()
			{
				IConsoleVariable* IDOEnableCVar = IConsoleManager::Get().FindConsoleVariable(IDOEnableCVarNames[0], false /*bTrackFrequentCalls*/);
				if (!IDOEnableCVar)
				{
					AddError(FString::Format(TEXT("Could not find CVar {0} — IDO iteration will not behave as expected."), {IDOEnableCVarNames[0]}));
				}
				// Use console priority: the preflight environment console-sets these CVars (e.g. to disable IDOs),
				// and any lower-priority Set would be silently ignored.
				switch (IDOIteration)
				{
					case 0:
					{
						if (IDOEnableCVar)
						{
							bPreviousIDOEnableCVar = IDOEnableCVar->GetBool();
							IDOEnableCVar->Set(false, ECVF_SetByConsole);
						}
						break;
					}
					case 1:
					{
						for (int32 I = 0; I < IDOEnableCVarCount; ++I)
						{
							if (IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(IDOEnableCVarNames[I], false /*bTrackFrequentCalls*/))
							{
								PreviousIDOCvarValues[I] = Cvar->GetBool();
								Cvar->Set(true, ECVF_SetByConsole);
							}
						}
						break;
					}
					default:
						checkf(false, TEXT("IDO iteration not supported"));
						break;
				}
			});

			AfterEach([this, IDOIteration]()
			{
				IConsoleVariable* IDOEnableCVar = IConsoleManager::Get().FindConsoleVariable(IDOEnableCVarNames[0], false /*bTrackFrequentCalls*/);
				if (!IDOEnableCVar)
				{
					AddError(TEXT("Could not find CVar 'IDO.Enable' — IDO iteration will not behave as expected."));
				}
				switch (IDOIteration)
				{
					case 0:
					{
						if (IDOEnableCVar)
						{
							IDOEnableCVar->Set(bPreviousIDOEnableCVar, ECVF_SetByConsole);
						}
						break;
					}
					case 1:
					{
						for (int32 I = 0; I < IDOEnableCVarCount; ++I)
						{
							if (IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(IDOEnableCVarNames[I], false /*bTrackFrequentCalls*/))
							{
								Cvar->Set(PreviousIDOCvarValues[I], ECVF_SetByConsole);
							}
						}
						break;
					}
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
				}, [this, InnerTests](int32 Iteration)
			{
				if (GDisabledPrefabTestSerializationTests & (1 << Iteration))
				{
					return;
				}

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
