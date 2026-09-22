// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimMixerDescReconcile.h"
#include "AnimMixerNodes/MovieSceneSequencerPlayerNode.h"
#include "AnimMixerOps/MovieSceneAnimMixerRootMotionOps.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "MovieSceneAnimMixerModule.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * Which backend a UAF injection target consumes.
 *
 * Both forms have to work at once for as long as actors set up for the old injection and actors
 * authored for anim nodes both exist, so this is decided per actor rather than by the console
 * variable alone. These cover the whole table, because getting it wrong either drives an actor with
 * a form it cannot read or lets both forms reach one pose.
 */

namespace UE::MovieScene::Tests
{

static constexpr EAutomationTestFlags GBackendArbitrationTestFlags =
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

static FAnimMixerBackendFacts MakeFacts(bool bHasModule, bool bSiteReported, bool bModuleIsNodeAuthored)
{
	FAnimMixerBackendFacts Facts;
	Facts.bHasModule = bHasModule;
	Facts.bSiteReported = bSiteReported;
	Facts.bModuleIsNodeAuthored = bModuleIsNodeAuthored;
	return Facts;
}

} // namespace UE::MovieScene::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAnimMixerBackendArbitration_OffIgnoresTheActor,
	"MovieScene.AnimMixer.BackendArbitration.OffIgnoresTheActor",
	UE::MovieScene::Tests::GBackendArbitrationTestFlags)
bool FAnimMixerBackendArbitration_OffIgnoresTheActor::RunTest(const FString&)
{
	using namespace UE::MovieScene;
	using namespace UE::MovieScene::Tests;

	// Turned off, nothing changes for a project that has not asked for the node backend, whatever the
	// actor happens to be set up for.
	for (int32 Combination = 0; Combination < 8; ++Combination)
	{
		const FAnimMixerBackendFacts Facts = MakeFacts(
			(Combination & 1) != 0, (Combination & 2) != 0, (Combination & 4) != 0);

		TestTrue(
			FString::Printf(TEXT("Off stays on programs for facts %d"), Combination),
			ResolveAnimMixerBackend(false, Facts) == EAnimMixerBackend::Tasks);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAnimMixerBackendArbitration_OnFollowsTheActor,
	"MovieScene.AnimMixer.BackendArbitration.OnFollowsTheActor",
	UE::MovieScene::Tests::GBackendArbitrationTestFlags)
bool FAnimMixerBackendArbitration_OnFollowsTheActor::RunTest(const FString&)
{
	using namespace UE::MovieScene;
	using namespace UE::MovieScene::Tests;

	// An actor set up for the old injection has no site of its own, and appending a program is the
	// only thing that reaches it. This is the case that must not regress while both kinds exist.
	TestTrue(
		TEXT("A graph with no site keeps its program"),
		ResolveAnimMixerBackend(true, MakeFacts(true, false, false)) == EAnimMixerBackend::Tasks);

	// A site node reported from this actor's graph. Appending a program as well would land it on top
	// of what the site already produced, so the program has to stop.
	TestTrue(
		TEXT("A graph whose site reported takes a tree"),
		ResolveAnimMixerBackend(true, MakeFacts(true, true, false)) == EAnimMixerBackend::Nodes);

	// A report only becomes readable the update after the graph runs. Remembering the module means a
	// second actor sharing it is not driven by a program for a frame first.
	TestTrue(
		TEXT("A module already known to be node authored takes a tree without its own report"),
		ResolveAnimMixerBackend(true, MakeFacts(true, false, true)) == EAnimMixerBackend::Nodes);

	// Nothing to drive either way, and claiming nodes here would suppress the program for an actor
	// whose module simply has not resolved yet.
	TestTrue(
		TEXT("No module at all keeps its program"),
		ResolveAnimMixerBackend(true, MakeFacts(false, false, false)) == EAnimMixerBackend::Tasks);

	TestTrue(
		TEXT("No module at all keeps its program even where a site reported"),
		ResolveAnimMixerBackend(true, MakeFacts(false, true, true)) == EAnimMixerBackend::Tasks);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAnimMixerBackendArbitration_ConsoleVariableGatesTheTree,
	"MovieScene.AnimMixer.BackendArbitration.ConsoleVariableGatesTheTree",
	UE::MovieScene::Tests::GBackendArbitrationTestFlags)
bool FAnimMixerBackendArbitration_ConsoleVariableGatesTheTree::RunTest(const FString&)
{
	using namespace UE::MovieScene;

	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Sequencer.AnimMixer.UseAnimOps"));
	if (!CVar)
	{
		AddError(TEXT("Sequencer.AnimMixer.UseAnimOps is not registered."));
		return false;
	}

	const bool bPrevious = CVar->GetBool();

	CVar->Set(false, ECVF_SetByCode);
	TestFalse(TEXT("Off produces no node tree"), ShouldUseAnimOpMixer());

	CVar->Set(true, ECVF_SetByCode);
	TestTrue(TEXT("On produces a node tree for a target to read"), ShouldUseAnimOpMixer());

	CVar->Set(bPrevious, ECVF_SetByCode);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAnimMixerBackendArbitration_SectionDescKeepsItsStorageWhenItsTypeChanges,
	"MovieScene.AnimMixer.NodeLifetime.SectionDescKeepsItsStorageWhenItsTypeChanges",
	UE::MovieScene::Tests::GBackendArbitrationTestFlags)
bool FAnimMixerBackendArbitration_SectionDescKeepsItsStorageWhenItsTypeChanges::RunTest(const FString&)
{
	using namespace UE::MovieScene;
	using namespace UE::MovieScene::DescReconcile;

	// A section changes what it contributes when its root motion settings do, and a section whose
	// contribution is the whole arrangement has its description published as the tree itself. Freeing
	// that storage to reinterpret it pulls it out from under any node built on it, and a section
	// publishes from its own system rather than from the mixer, so the anim worker may be reading it.
	FAnimMixerNodeDescPtr SectionDesc;

	FMovieSceneSequencerPlayerNodeDesc& AsPlayer =
		GetOrCreateSectionDesc<FMovieSceneSequencerPlayerNodeDesc>(SectionDesc);
	AsPlayer.CurrentTime = 0.25f;

	// What a live node holds: the description itself, and the tree it was published as.
	const FAnimMixerNodeDescPtr PublishedTree = SectionDesc;
	const void* PublishedStorage = &SectionDesc->Get<UE::UAF::FUAFAnimNodeDesc>();

	FMovieSceneApplyRootMotionOverrideOpDesc& AsOverride =
		GetOrCreateSectionDesc<FMovieSceneApplyRootMotionOverrideOpDesc>(SectionDesc);
	AsOverride.ChildBoneIndex = 1;

	TestTrue(
		TEXT("Changing the contribution's type publishes a new description rather than reusing the storage"),
		&SectionDesc->Get<UE::UAF::FUAFAnimNodeDesc>() != PublishedStorage);

	TestTrue(
		TEXT("The description already published stays alive"),
		PublishedTree.IsValid() && PublishedTree->IsValid());

	// Reading it is what a node does every update, so it has to still be the type it was built from.
	TestTrue(
		TEXT("The description already published still holds what it held"),
		PublishedTree->GetScriptStruct() == FMovieSceneSequencerPlayerNodeDesc::StaticStruct()
			&& PublishedTree->Get<FMovieSceneSequencerPlayerNodeDesc>().CurrentTime == 0.25f);

	// Asking again for the type it already is must not churn the allocation, or every section would
	// rebuild its nodes every evaluation and lose whatever they had accumulated.
	const void* OverrideStorage = &SectionDesc->Get<UE::UAF::FUAFAnimNodeDesc>();
	GetOrCreateSectionDesc<FMovieSceneApplyRootMotionOverrideOpDesc>(SectionDesc);

	TestTrue(
		TEXT("Asking for the type it already is keeps the same description"),
		&SectionDesc->Get<UE::UAF::FUAFAnimNodeDesc>() == OverrideStorage);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
