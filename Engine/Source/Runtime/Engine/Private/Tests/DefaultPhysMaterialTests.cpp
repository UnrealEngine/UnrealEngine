// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "UObject/GarbageCollection.h"
#include "UObject/GarbageCollectionGlobals.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDefaultPhysMaterialGarbageCollectionTest, "System.Engine.Physics.DefaultPhysMaterial.GarbageCollection", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace UE::Engine::Private::DefaultPhysMaterialTests
{
	UPhysicalMaterial* NewTestMaterial(EPhysicalSurface SurfaceType)
	{
		UPhysicalMaterial* Material = NewObject<UPhysicalMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
		Material->SurfaceType = SurfaceType;
		return Material;
	}

	// The setter also fills in the deprecated member, which is a UPROPERTY; clearing it leaves the engine's own reference to
	// the material as the only one
	void ClearDeprecatedMember()
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		GEngine->DefaultPhysMaterial = nullptr;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
}

bool FDefaultPhysMaterialGarbageCollectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Engine::Private::DefaultPhysMaterialTests;

	if (!TestNotNull(TEXT("GEngine"), GEngine))
	{
		return false;
	}

	TStrongObjectPtr<UPhysicalMaterial> OriginalMaterial(GEngine->GetDefaultPhysMaterial());
	if (!TestNotNull(TEXT("Default physical material before the test"), OriginalMaterial.Get()))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		GEngine->SetDefaultPhysMaterial(OriginalMaterial.Get());
	};

	// Only the engine's AddReferencedObjects keeps the material alive
	{
		TWeakObjectPtr<UPhysicalMaterial> Material(NewTestMaterial(SurfaceType5));
		GEngine->SetDefaultPhysMaterial(Material.Get());
		ClearDeprecatedMember();

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

		TestTrue(TEXT("Default physical material survives garbage collection"), Material.IsValid());
		TestTrue(TEXT("Getter returns the surviving material"), GEngine->GetDefaultPhysMaterial() == Material.Get());
		TestTrue(TEXT("IsDefaultPhysMaterial recognizes the surviving material"), GEngine->IsDefaultPhysMaterial(Material.Get()));
		TestEqual(TEXT("PhysicsCore's default surface type after garbage collection"), UPhysicalMaterial::DetermineSurfaceType(nullptr), SurfaceType5);
	}

	// A material that was MaybeUnreachable when an incremental reachability pass started, set as the default between
	// iterations, has to be marked reachable by the setter: the pass may have scanned the engine already
#if UE_WITH_GC_BARRIER
	{
		IConsoleVariable* AllowIncrementalReachability = IConsoleManager::Get().FindConsoleVariable(TEXT("gc.AllowIncrementalReachability"));
		IConsoleVariable* IncrementalReachabilityTimeLimit = IConsoleManager::Get().FindConsoleVariable(TEXT("gc.IncrementalReachabilityTimeLimit"));
		if (TestNotNull(TEXT("gc.AllowIncrementalReachability"), AllowIncrementalReachability)
			&& TestNotNull(TEXT("gc.IncrementalReachabilityTimeLimit"), IncrementalReachabilityTimeLimit))
		{
			// Restored at the priority they were set with, so that the test doesn't leave them marked as set by code
			const int32 PreviousAllow = AllowIncrementalReachability->GetInt();
			const EConsoleVariableFlags PreviousAllowSetBy = EConsoleVariableFlags(AllowIncrementalReachability->GetFlags() & ECVF_SetByMask);
			const float PreviousTimeLimit = IncrementalReachabilityTimeLimit->GetFloat();
			const EConsoleVariableFlags PreviousTimeLimitSetBy = EConsoleVariableFlags(IncrementalReachabilityTimeLimit->GetFlags() & ECVF_SetByMask);
			ON_SCOPE_EXIT
			{
				FinalizeIncrementalReachabilityAnalysis();
				AllowIncrementalReachability->Set(PreviousAllow, PreviousAllowSetBy);
				IncrementalReachabilityTimeLimit->Set(PreviousTimeLimit, PreviousTimeLimitSetBy);
			};
			AllowIncrementalReachability->Set(1, ECVF_SetByCode);
			IncrementalReachabilityTimeLimit->Set(0.000001f, ECVF_SetByCode);

			// Nothing references it yet: the pass marks it MaybeUnreachable like any other unreferenced object
			TWeakObjectPtr<UPhysicalMaterial> Material(NewTestMaterial(SurfaceType6));

			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, false);
			if (IsIncrementalReachabilityAnalysisPending())
			{
				GEngine->SetDefaultPhysMaterial(Material.Get());
				ClearDeprecatedMember();
				FinalizeIncrementalReachabilityAnalysis();

				TestTrue(TEXT("Material set as the default during incremental reachability survives it"), Material.IsValid());
				TestTrue(TEXT("Getter returns the material set during incremental reachability"), Material.IsValid() && GEngine->GetDefaultPhysMaterial() == Material.Get());
			}
			else
			{
				AddWarning(TEXT("Incremental reachability finished in one iteration, so setting the default between iterations was not tested"));
			}
		}
	}
#endif // UE_WITH_GC_BARRIER

	// Reference elimination clears the engine's reference to a material marked as garbage, and PhysicsCore's copy with it
	if (!UObjectBaseUtility::IsGarbageEliminationEnabled())
	{
		AddWarning(TEXT("Garbage elimination is disabled, so clearing the reference to a default marked as garbage was not tested"));
	}
	else
	{
		UPhysicalMaterial* Material = NewTestMaterial(SurfaceType7);
		TWeakObjectPtr<UPhysicalMaterial> WeakMaterial(Material);
		GEngine->SetDefaultPhysMaterial(Material);
		ClearDeprecatedMember();
		Material->MarkAsGarbage();
		Material = nullptr;

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

		TestFalse(TEXT("Default physical material marked as garbage is collected"), WeakMaterial.IsValid(true));
		TestEqual(TEXT("PhysicsCore's default surface type once its material is collected"), UPhysicalMaterial::DetermineSurfaceType(nullptr), SurfaceType_Default);
		// A host without content sets a default that isn't at the configured path, and then there is nothing to load
		if (FSoftObjectPath(OriginalMaterial.Get()) == GEngine->DefaultPhysMaterialName)
		{
			TestTrue(TEXT("Getter loads the configured default again"), GEngine->GetDefaultPhysMaterial() == OriginalMaterial.Get());
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
