// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharacterDeferredVisualizationTest.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCharacterDeferredVisualizationTest)

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/SkeletalMesh.h"
#include "MassCharacterFragments.h"
#include "MassCharacterProcessors.h"
#include "MassCharacterSubsystem.h"
#include "MassCharactersTestFixtures.h"
#include "MassRepresentationFragments.h"
#include "UObject/Package.h"

namespace UE::MassCharacters::Tests
{
struct FDeferredVisualizationTest : FCharacterTestBase
{
	virtual bool InstantTest() override
	{
		UMassCharacterDeferredTestVisualizationHandler* Handler = NewAutoDestroyObject<UMassCharacterDeferredTestVisualizationHandler>();
		FMassCharacterInstancedVisualizationParameters Parameters;
		Parameters.VisualizationLookupObject = Handler;
		FMassArchetypeSharedFragmentValues SharedFragments;
		SharedFragments.Add(EntityManager->GetOrCreateConstSharedFragment(Parameters));

		FMassCharacterVisualizationFragment Visualization;
		Visualization.VisualizationData = FMassCharacterVisualizationKey(GetTransientPackage());
		TArray<FInstancedStruct> InitialFragments;
		InitialFragments.Add(FInstancedStruct::Make(Visualization));
		InitialFragments.Add(FInstancedStruct::Make<FMassRepresentationFragment>());
		const UScriptStruct* Types[] = { FMassCharacterClientVisInitTag::StaticStruct() };
		const FMassEntityHandle Entity = CreateEntity(Types, InitialFragments, SharedFragments);
		const FMassEntityHandle SharingEntity = CreateEntity(Types, InitialFragments, SharedFragments);

		AITEST_TRUE("The first pending pass runs", RunProcessor<UMassCharacterVisInitProcessor>());
		AITEST_TRUE("Pending entities retain their init tag", HasTag<FMassCharacterClientVisInitTag>(Entity));
		AITEST_FALSE("Pending entities have no mesh", GetFragment<FMassRepresentationFragment>(Entity)->SkinnedMeshDescHandle.IsValid());
		AITEST_TRUE("A second pending pass runs", RunProcessor<UMassCharacterVisInitProcessor>());
		AITEST_EQUAL("Each pending entity retries once per pass", Handler->ResolveCount, 4);

		FSkinnedMeshInstanceVisualizationDesc Description;
		Description.Meshes.AddDefaulted_GetRef().Asset = NewAutoDestroyObject<USkeletalMesh>();
		Handler->Handle = CharacterSubsystem->FindOrAddSkinnedMeshVisualizationDesc(Description);
		AITEST_TRUE("The runtime description registers", Handler->Handle.IsValid());
		Handler->bPending = false;
		AITEST_TRUE("The completion pass runs", RunProcessor<UMassCharacterVisInitProcessor>());
		AITEST_TRUE("The entity binds the completed description", GetFragment<FMassRepresentationFragment>(Entity)->SkinnedMeshDescHandle == Handler->Handle);
		AITEST_TRUE("Entities using the same key share the result", GetFragment<FMassRepresentationFragment>(SharingEntity)->SkinnedMeshDescHandle == Handler->Handle);
		AITEST_TRUE("The entity records its binding", GetFragment<FMassCharacterVisualizationFragment>(Entity)->VisualizationHandle == Handler->Handle);
		AITEST_TRUE("The sharing entity records its binding", GetFragment<FMassCharacterVisualizationFragment>(SharingEntity)->VisualizationHandle == Handler->Handle);
		AITEST_TRUE("The subsystem recognizes the runtime key", CharacterSubsystem->IsDescForVisualizationObject(Handler->Handle, GetTransientPackage()));
		AITEST_FALSE("Completed entities leave the retry query", HasTag<FMassCharacterClientVisInitTag>(Entity));
		AITEST_FALSE("Every completed entity leaves the retry query", HasTag<FMassCharacterClientVisInitTag>(SharingEntity));
		AITEST_TRUE("An extra pass runs", RunProcessor<UMassCharacterVisInitProcessor>());
		AITEST_EQUAL("Completed entities are not resolved again", Handler->ResolveCount, 6);

		// Failure is terminal too; otherwise one unsupported outfit would be retried every frame.
		Handler->Handle = FSkinnedMeshInstanceVisualizationDescHandle();
		const FMassEntityHandle FailedEntity = CreateEntity(Types, InitialFragments, SharedFragments);
		GetTestRunner().AddExpectedErrorPlain(TEXT("could not resolve visualization object"), EAutomationExpectedErrorFlags::Contains, 1);
		AITEST_TRUE("The failed pass runs", RunProcessor<UMassCharacterVisInitProcessor>());
		AITEST_FALSE("Failed requests stop retrying", HasTag<FMassCharacterClientVisInitTag>(FailedEntity));
		AITEST_FALSE("Failed requests remain unbound", GetFragment<FMassRepresentationFragment>(FailedEntity)->SkinnedMeshDescHandle.IsValid());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FDeferredVisualizationTest, "System.Mass.Characters.VisInit.DeferredHandler", WorldTestFlags);
}

#endif
