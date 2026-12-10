// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/Element.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/EntityManager.h"
#include "MassCoreModuleState.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassElementTypeSweepTest
{

/** Creates a tag type after every module registered, so the module element ledger never reports it. */
static const UScriptStruct* CreateRuntimeTagType()
{
	const FName TypeName = MakeUniqueObjectName(GetTransientPackage(), UScriptStruct::StaticClass(), TEXT("MassElementTypeSweepTestTag"));
	UScriptStruct* TagType = NewObject<UScriptStruct>(GetTransientPackage(), TypeName);
	// rooted for the rest of the process: the element tracker keeps the index a sweep gives the type
	TagType->AddToRoot();
	TagType->SetSuperStruct(FMassTag::StaticStruct());
	TagType->StaticLink(true);
	return TagType;
}

static void InitializeNewEntityManager()
{
	const TSharedRef<FMassEntityManager> EntityManager = MakeShareable(new FMassEntityManager());
	FMassEntityManagerStorageInitParams InitializationParams;
	InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
	EntityManager->Initialize(InitializationParams);
	EntityManager->Deinitialize();
}

/**
 * Both sides of the gate on FMassEntityManager::Initialize's element type sweep, against a type only a sweep can find.
 * A manager initialized with no sweep requested leaves the type unregistered.
 * A manager initialized after UE::Mass::Private::MarkElementTypeSweepPending registers it.
 */
struct FElementTypeSweep_RunsOnlyWhenRequested : FAITestBase
{
	virtual bool InstantTest() override
	{
		// consumes any request made before the test
		InitializeNewEntityManager();

		const TNotNull<const UScriptStruct*> TagType = CreateRuntimeTagType();
		const FStructTracker& ElementTracker = UE::Mass::FElementBitSetBaseStructTrackerWrapper::StructTracker;

		InitializeNewEntityManager();
		AITEST_EQUAL("A manager initialized with no sweep requested is expected to leave the new type unregistered"
			, ElementTracker.FindStructTypeIndex(TagType), static_cast<int32>(INDEX_NONE));

		UE::Mass::Private::MarkElementTypeSweepPending();
		InitializeNewEntityManager();
		const int32 TagIndex = ElementTracker.FindStructTypeIndex(TagType);
		AITEST_TRUE("A manager initialized after a sweep request is expected to register the new type", TagIndex != INDEX_NONE);
		AITEST_TRUE("The new type is expected to be classified as a tag"
			, UE::Mass::FElementBitSet::GetTypeBitArray(UE::Mass::EElementType::Tag).IsBitSet(TagIndex));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FElementTypeSweep_RunsOnlyWhenRequested, "System.Mass.EntityManager.ElementTypeSweepRunsOnlyWhenRequested");

} // namespace FMassElementTypeSweepTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
