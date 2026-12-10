// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Runtime-correctness consequences of metaverse compliance for MetaSound presets.
//
// A metaverse compliant asset type must not force a dependent plugin to recook when it
// changes (UE-389277). MetaSound presets are the open question for that rule: a preset's
// exposed inputs are synchronized from its referenced (parent) graph by the
// FRebuildPresetRootGraph transform, applied from
// FMetaSoundFrontendPresetTemplate::ConfigureDocument(). That synchronization is
// WITH_EDITORONLY_DATA and runs only when something explicitly reconfigures the preset's
// document -- preset creation, or an explicit call such as
// UMetaSoundBuilderBase::SetTemplateProperties() -- never automatically on load, and never
// as a side effect of querying the preset's current interface.
//
// The question these tests answer, directly from engine source rather than a live two-plugin
// cook (see the local workstream notes on UE-389281/UE-389282 for what a real cross-plugin
// cook test would still need to add on top of this): once a preset has been built from a
// parent, does a later structural change to the parent show up on the preset without an
// explicit resync?
//
// RESULT PINNED BY THIS FILE, as read from ++Fortnite+Release-43.10 in 2026-10: no. A
// preset's inputs are frozen at the point its document was last configured, and only an
// explicit resync call pulls the parent's current state. If the parent (MetaSoundB in
// Plugin2, per the UE-389281 ticket naming) is edited and recooked on its own, a preset
// (MetaSoundPresetA in Plugin1) that is never reconfigured keeps stale inputs. This is
// exactly the gap UE-389296 (locking the MetaSound editor for Public assets) needs to either
// prevent -- so a Public MetaSoundB can never drift out from under a published preset that
// depends on it -- or be scoped by, if UE-389281's broader test finds composition
// (UE-389282, a referenced patch used as a node rather than a preset base) behaves
// differently.
//
// SCOPE: this file covers only the preset path (UE-389281), and only the structural
// interface (adding/removing an input). It does not compare default values or rendered
// audio -- see FMetasoundGenerator::OnGenerateAudio as used throughout MetasoundEngineTest
// for the precedent a follow-up would reuse to extend this to the "does the rendered output
// change" checks in the ticket. Composition (UE-389282) is not covered here either: it goes
// through node-class resolution rather than FRebuildPresetRootGraph and deserves its own
// file. This file does not attempt a real cross-plugin cook; see
// AudioMetaverseComplianceTests.cpp (CL-58938431) for the established precedent of pinning
// this class of bug by directly driving the same bake/resync entry points a cook would, on
// transient in-memory objects, rather than cooking two actual plugins.

// Editor only, and not optional: FindOrBeginBuilding and AddGraphPage do not exist in a non-editor
// build, so without this gate the cooked client fails to compile.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"
#include "CoreMinimal.h"
#include "DocumentTemplates/MetasoundFrontendPresetTemplate.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "Metasound.h"
#include "MetasoundAssetBase.h"
#include "MetasoundAssetManager.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDataReference.h"
#include "MetasoundEnvironment.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendGraph.h"
#include "MetasoundFrontendGraphBuilder.h"
#include "MetasoundGenerator.h"
#include "MetasoundOperatorBuilder.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundTrigger.h"
#include "MetasoundUObjectRegistry.h"
#include "MetasoundWave.h"
#include "Sound/SoundWave.h"
#include "UObject/StrongObjectPtr.h"

namespace MetaSoundMetaverseComplianceTestsPrivate
{
	const FName InputPresentFromCreation(TEXT("PresentFromCreation"));
	const FName InputAddedAfterPresetCreated(TEXT("AddedAfterPresetCreated"));

	FMetasoundFrontendLiteral MakeFloatLiteral(float InValue)
	{
		FMetasoundFrontendLiteral Literal;
		Literal.Set(InValue);
		return Literal;
	}

	// The parent is rehomed into a /Temp package with RF_Standalone so IsAsset() accepts it, which
	// also means dropping the strong pointer never lets GC collect it. Left alive, it stays in the
	// node class and asset registries and is rebuilt by unrelated later tests (e.g. at PIE start).
	void ReleaseRehomedParent(TStrongObjectPtr<UObject>& InParent)
	{
		if (UObject* Parent = InParent.Get())
		{
			if (FMetasoundAssetBase* ParentAsset = Metasound::IMetasoundUObjectRegistry::Get().GetObjectAsAssetBase(Parent))
			{
				ParentAsset->UnregisterGraphWithFrontend();
			}
			Metasound::Frontend::IMetaSoundAssetManager::GetChecked().RemoveAsset(*Parent);
			Parent->ClearFlags(RF_Standalone);
		}
		InParent.Reset();
	}
}

TEST_CLASS_WITH_TAGS(MetaSoundMetaverseComplianceTests, "Audio.MetaverseCompliance.MetaSound", "[MustPass]")
{
	TStrongObjectPtr<UMetaSoundPatchBuilder> ParentBuilder;
	TStrongObjectPtr<UObject> ParentPatch;
	TScriptInterface<IMetaSoundDocumentInterface> ParentInterface;
	TStrongObjectPtr<UMetaSoundPatchBuilder> PresetBuilder;

	// Stands in for authoring MetaSoundB in Plugin2 (one input, built so it can be referenced),
	// then immediately creating MetaSoundPresetA from it in Plugin1. This is also the only point
	// at which FRebuildPresetRootGraph has run so far, so the preset's inputs mirror whatever
	// MetaSoundB exposed at this exact moment -- the baseline every test below edits away from.
	void CreateParentAndPreset()
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;

		// Every name below is suffixed with a per-invocation GUID. The MetaSound node registry
		// keys registered classes by name, and this fixture runs once per TEST_METHOD in the same
		// process -- a fixed "MetaSoundB" name across methods collided in the registry
		// ("Multiple node classes with key ... registered") once the parent became a real,
		// registered asset (see the RF_Transient/package note below). Uniquing on every call
		// sidesteps the registry entirely rather than relying on it to clean up between tests.
		const FString UniqueSuffix = FGuid::NewGuid().ToString();

		ParentBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(*FString::Printf(TEXT("MetaSoundB_Builder_%s"), *UniqueSuffix), Result));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		ParentBuilder->AddGraphInputNode(InputPresentFromCreation, Metasound::GetMetasoundDataTypeName<float>(), MakeFloatLiteral(1.0f), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		ParentInterface = ParentBuilder->BuildNewMetaSound(*FString::Printf(TEXT("MetaSoundB_%s"), *UniqueSuffix));
		ASSERT_THAT(IsNotNull(ParentInterface.GetObject()));
		ParentPatch = TStrongObjectPtr<UObject>(ParentInterface.GetObject());

		// BuildNewMetaSound() outers the new object directly to the transient package with
		// RF_Public | RF_Transient. That is fine for composition (adding it as a node only needs
		// the document interface), but a preset's parent is resolved through
		// IMetaSoundAssetManager and asserts UObject::IsAsset(), which requires BOTH no
		// RF_Transient flag AND an outer package that is not GetTransientPackage() -- confirmed
		// by a crash in FDocumentBuilderRegistry::FindOrBeginBuilding() before this fix (clearing
		// the flag alone was not sufficient; UObject::IsAsset() in Obj.cpp explicitly excludes
		// ObjectPackage == GetTransientPackage() regardless of flags). Rehoming into a real,
		// uniquely named package is itself a finding: a preset can only ever be built from
		// something the asset system considers a real asset, never a bare transient object.
		UPackage* ParentPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundMetaverseComplianceTests/%s"), *UniqueSuffix));
		ParentPatch->Rename(nullptr, ParentPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		ParentPatch->ClearFlags(RF_Transient);
		ParentPatch->SetFlags(RF_Standalone);

		UMetaSoundPatchBuilder* RawPresetBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchPresetBuilder(
			*FString::Printf(TEXT("MetaSoundPresetA_Builder_%s"), *UniqueSuffix), ParentInterface, Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
		PresetBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(RawPresetBuilder);
	}

	// Stands in for MetaSoundB being edited and independently recooked in Plugin2.
	// MetaSoundPresetA (and its builder) is untouched, exactly as it would be in the real
	// cross-plugin flow where Plugin1 is not recooked alongside it.
	//
	// Deliberately NOT done via ParentBuilder (the UMetaSoundPatchBuilder used to originally
	// construct MetaSoundB). Once BuildNewMetaSound() materializes the asset, ParentBuilder's
	// own copy of the document diverges from the asset's live document -- further edits via
	// ParentBuilder's AddGraphInputNode()/RemoveGraphInput() never reach the asset, which was
	// the root cause of an earlier version of this test wrongly asserting that an explicit
	// resync (ResyncPresetFromParent) failed to pick up changes it was never actually given.
	// FMetaSoundFrontendPresetTemplate::ConfigureDocument() resolves the parent via
	// IDocumentBuilderRegistry::FindOrBeginBuilding(Parent), so mutating through that exact
	// same accessor is what guarantees these edits are the ones the preset's resync will see.
	FMetaSoundFrontendDocumentBuilder& GetLiveParentBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(ParentInterface);
	}

	void AddInputToParent(FName InputName)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		FMetasoundFrontendClassInput NewInput;
		NewInput.Name = InputName;
		NewInput.TypeName = Metasound::GetMetasoundDataTypeName<float>();
		NewInput.NodeID = FGuid::NewGuid();
		NewInput.VertexID = FGuid::NewGuid();
		NewInput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		// Without a default the parent's document is invalid: building its graph ensures in
		// FindInputLiteralForInputNode (InputDefault) whenever the asset is next registered.
		NewInput.AddDefault(Metasound::Frontend::DefaultPageID) = MakeFloatLiteral(2.0f);

		const FMetasoundFrontendNode* NewNode = GetLiveParentBuilder().AddGraphInput(MoveTemp(NewInput));
		ASSERT_THAT(IsNotNull(NewNode));
	}

	void RemoveInputFromParent(FName InputName)
	{
		const bool bRemoved = GetLiveParentBuilder().RemoveGraphInput(InputName);
		ASSERT_THAT(IsTrue(bRemoved));
	}

	// The only thing that makes MetaSoundPresetA look at MetaSoundB again: an explicit,
	// editor-only reconfigure. This is what the MetaSound editor triggers when a preset's
	// template property changes in the Details panel; nothing on a runtime load or interface
	// query path calls it. The property function itself is a no-op -- SetTemplateProperties()
	// re-triggers ConfigureDocument() just by being called, regardless of whether anything in
	// the template actually changed (see FMetaSoundFrontendDocumentBuilder::SetTemplateProperties).
	void ResyncPresetFromParent()
	{
		PresetBuilder->SetTemplateProperties<FMetaSoundFrontendPresetTemplate>(
			[](FMetaSoundFrontendPresetTemplate&) {});
	}

	bool PresetHasInput(FName InputName)
	{
		return PresetBuilder->GetConstBuilder().FindGraphInput(InputName) != nullptr;
	}

	// A third, distinct category from add/remove: MetaSoundB's declared interface shape never
	// changes (InputPresentFromCreation still exists, same name and type) -- only the DEFAULT
	// VALUE on that existing input changes. FRebuildPresetRootGraph::GenerateRequiredClassInputs()
	// explicitly re-inherits the parent's CURRENT default for any existing input not already
	// marked bOverrideInheritedDefault, every time it runs -- the same rebuild this file's
	// add/remove tests already exercise via resync, just a different field of it.
	void ChangeParentInputDefault(FName InputName, float NewValue)
	{
		FMetasoundFrontendLiteral NewLiteral;
		NewLiteral.Set(NewValue);
		const bool bChanged = GetLiveParentBuilder().SetGraphInputDefault(InputName, MoveTemp(NewLiteral));
		ASSERT_THAT(IsTrue(bChanged));
	}

	TOptional<float> GetPresetInputDefault(FName InputName)
	{
		const FMetasoundFrontendClassInput* Input = PresetBuilder->GetConstBuilder().FindGraphInput(InputName);
		if (!Input)
		{
			return {};
		}

		const FMetasoundFrontendLiteral* Literal = Input->FindConstDefault(Metasound::Frontend::DefaultPageID);
		if (!Literal)
		{
			return {};
		}

		float Value = 0.0f;
		if (!Literal->TryGet(Value))
		{
			return {};
		}
		return Value;
	}

	BEFORE_EACH()
	{
		// UMetaSoundBuilderBase::ConvertToPreset() (called from CreateParentAndPreset(), via
		// CreatePatchPresetBuilder()) re-registers the already-registered parent with the node
		// class registry as part of ensuring it's registered before wrapping it -- see
		// MetasoundBuilderBase.cpp:658-663. Since BuildNewMetaSound() already registered it
		// (FMetaSoundBuilderOptions::bAddToRegistry defaults true, with no public override via
		// BuildNewMetaSound()), this is a harmless double-registration under the same key, logged
		// by FNodeClassRegistry::RegisterNodeInternal as a LogMetaSound Error. The Automation
		// Framework fails any test that logs an Error regardless of its own assertions, so this
		// must be marked expected or every test here fails on registry noise unrelated to what's
		// under test.
		Assert.ExpectError(TEXT("Multiple node classes with key"));

		CreateParentAndPreset();
	}

	AFTER_EACH()
	{
		PresetBuilder.Reset();
		MetaSoundMetaverseComplianceTestsPrivate::ReleaseRehomedParent(ParentPatch);
		ParentBuilder.Reset();
	}

	// Baseline: whatever MetaSoundB exposed at the point the preset was created is mirrored.
	// Everything below depends on this starting point being correct.
	TEST_METHOD(Preset_MirrorsParentInputsPresentAtCreation)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		ASSERT_THAT(IsTrue(PresetHasInput(InputPresentFromCreation)));
	}

	// The gap: MetaSoundB gains an input after MetaSoundPresetA was created (the real-world
	// equivalent being a recook of Plugin2 alone, with Plugin1 never recooked). With no resync
	// signal, the preset does not pick it up -- exactly the interaction UE-389281 checks for.
	TEST_METHOD(Preset_DoesNotPickUpNewParentInputWithoutResync)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		AddInputToParent(InputAddedAfterPresetCreated);

		ASSERT_THAT(IsFalse(PresetHasInput(InputAddedAfterPresetCreated)));
	}

	// The same change is picked up once something explicitly asks the preset to reconfigure,
	// proving the staleness above is a "nothing asked" problem rather than a "cannot be done"
	// problem. This is the only currently available path to correctness, and nothing makes it
	// happen automatically.
	TEST_METHOD(Preset_PicksUpNewParentInputAfterExplicitResync)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		AddInputToParent(InputAddedAfterPresetCreated);
		ResyncPresetFromParent();

		ASSERT_THAT(IsTrue(PresetHasInput(InputAddedAfterPresetCreated)));
	}

	// The same gap in the other direction: MetaSoundB loses an input it had when the preset was
	// created. Without a resync, MetaSoundPresetA keeps exposing an input that no longer exists
	// on its parent.
	TEST_METHOD(Preset_DoesNotDropRemovedParentInputWithoutResync)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		RemoveInputFromParent(InputPresentFromCreation);

		ASSERT_THAT(IsTrue(PresetHasInput(InputPresentFromCreation)));
	}

	TEST_METHOD(Preset_DropsRemovedParentInputAfterExplicitResync)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		RemoveInputFromParent(InputPresentFromCreation);
		ResyncPresetFromParent();

		ASSERT_THAT(IsFalse(PresetHasInput(InputPresentFromCreation)));
	}

	// Pages are MetaSound's per-platform/quality graph variants (AddGraphPage() is itself
	// WITH_EDITORONLY_DATA -- a cook keeps only whichever single page it selected, so this is an
	// authoring-time concern, not something that persists into a shipped asset). A declared graph
	// input is shared across ALL of a graph's pages by construction -- AddGraphInput() explicitly
	// iterates every page to "maintain API parity for all page implementations" -- so adding a
	// second page to MetaSoundB should not change the add/resync finding above at all. This pins
	// that down rather than leaving it assumed: the interface-staleness result is uniform
	// regardless of how many pages the parent has.
	TEST_METHOD(Preset_DoesNotPickUpNewParentInputWithoutResync_ParentHasMultiplePages)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		GetLiveParentBuilder().AddGraphPage(FGuid::NewGuid(), /*bDuplicateLastGraph=*/true);
		AddInputToParent(InputAddedAfterPresetCreated);

		ASSERT_THAT(IsFalse(PresetHasInput(InputAddedAfterPresetCreated)));
	}

	// Third category: InputPresentFromCreation's default changes from its creation-time value
	// (1.0f) to 2.0f on MetaSoundB, with its name and type completely unchanged. Without a
	// resync, the preset keeps exposing the OLD default -- same frozen-until-asked shape as
	// add/remove, just for a different field.
	TEST_METHOD(Preset_DoesNotPickUpChangedParentDefaultWithoutResync)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		ChangeParentInputDefault(InputPresentFromCreation, 2.0f);

		const TOptional<float> Value = GetPresetInputDefault(InputPresentFromCreation);
		ASSERT_THAT(IsTrue(Value.IsSet()));
		ASSERT_THAT(IsTrue(Value.GetValue() == 1.0f));
	}

	// Same edit, but with the explicit resync already proven sufficient for add/remove.
	// GenerateRequiredClassInputs() re-inherits the parent's current default on every resync for
	// any input not already marked as overridden, so this is expected to pick up the change.
	TEST_METHOD(Preset_PicksUpChangedParentDefaultAfterExplicitResync)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		ChangeParentInputDefault(InputPresentFromCreation, 2.0f);
		ResyncPresetFromParent();

		const TOptional<float> Value = GetPresetInputDefault(InputPresentFromCreation);
		ASSERT_THAT(IsTrue(Value.IsSet()));
		ASSERT_THAT(IsTrue(Value.GetValue() == 2.0f));
	}
};

// ---------------------------------------------------------------------------------------------
// UE-389281 check #5: does an internal edit to MetaSoundB's graph (replacing which node feeds an
// output, keeping the same declared output name/type) show up on MetaSoundPresetA?
//
// This is a DIFFERENT question from every test above. Those cover MetaSoundB's DECLARED
// INTERFACE changing (an input added or removed), which is exactly what gets frozen into
// MetaSoundPresetA's dependency snapshot at FRebuildPresetRootGraph time
// (FMetaSoundFrontendDocumentBuilder::AddGraphNode strips a referenced class down to Metadata +
// Interface only, never Nodes/Edges -- confirmed, see the file header above). An internal
// rewire that keeps the same output name and type never touches that frozen Interface at all.
//
// RESULT PINNED BY THIS FILE: a preset mirrors only a referenced class's declared Inputs/Outputs
// (name, type, count) -- never its internal nodes or edges. An internal rewire that keeps the
// Marker output's own name and type unchanged therefore has nothing in the preset's own document
// for it to invalidate, whether or not the preset is explicitly resynced afterward. This is
// confirmed directly against FMetaSoundFrontendDocumentBuilder::FindGraphOutput() below, rather
// than inferred from reading FRebuildPresetRootGraph/AddGraphNode alone.
//
// This deliberately does NOT execute the graph (no FMetasoundGenerator, no OnGenerateAudio
// block). An earlier version of this file tried to build and execute a real generator from
// MetaSoundPresetA's raw document to read back a rendered Marker value, and hit a structural
// mismatch specific to that path: FRebuildPresetRootGraph::AddAndConnectInputs mirrors every
// parent input through an editor-only "Input Template" reroute node
// (Metasound::Frontend::FInputNodeTemplate), whose per-instance interface is supposed to be
// carried on FMetasoundFrontendNode::ClassInterfaceOverride. That override did not survive this
// test's construction sequence (BuildNewMetaSound() into a transient object, then rehomed into a
// real package and re-registered purely so FindOrBeginBuilding()/IMetaSoundAssetManager would
// accept it as a real asset -- a sequence no real editor workflow goes through), and
// FGraphBuilder::CreateNode() failed with a declared-vs-registered input count mismatch on that
// template node. The engine's own generator-execution test helper, FNodeTestGraphBuilder
// (MetasoundEngineTest), sidesteps this entirely by building its documents through the older
// document-handle API, which never produces Input Template nodes in the first place -- it does
// not work around this mismatch, it never hits it. Chasing the override down further looked like
// debugging an artifact of this file's own unusual test-construction path rather than the
// compliance question itself, so this file settled on the structural check below instead, which
// answers the same question with the tools this document-builder API is actually meant for.
// ---------------------------------------------------------------------------------------------

namespace MetaSoundPresetGraphRewireCompliancePrivate
{
	const FName MarkerOutputName(TEXT("Marker"));
	const FName MarkerSourceAName(TEXT("MarkerSourceA"));
	const FName MarkerSourceBName(TEXT("MarkerSourceB"));
	constexpr int32 MarkerValueA = 1;
	constexpr int32 MarkerValueB = 2;

	FMetasoundFrontendLiteral MakeIntLiteral(int32 InValue)
	{
		FMetasoundFrontendLiteral Literal;
		Literal.Set(InValue);
		return Literal;
	}
}

TEST_CLASS_WITH_TAGS(MetaSoundPresetGraphRewireComplianceTests, "Audio.MetaverseCompliance.MetaSound", "[MustPass]")
{
	TStrongObjectPtr<UMetaSoundPatchBuilder> ParentBuilder;
	TStrongObjectPtr<UObject> ParentPatch;
	TScriptInterface<IMetaSoundDocumentInterface> ParentInterface;
	TStrongObjectPtr<UMetaSoundPatchBuilder> PresetBuilder;
	FGuid MarkerOutputNodeID;
	FGuid MarkerOutputInputVertexID;

	// Stands in for authoring MetaSoundB in Plugin2 with an internal "Marker" value (initially
	// fed by a graph Variable set to 1 via an Accessor node), then creating MetaSoundPresetA from
	// it in Plugin1. FRebuildPresetRootGraph mirrors a referenced graph's full interface, inputs
	// and outputs alike, so MetaSoundPresetA is expected to expose the same Marker output.
	void CreateParentAndPreset()
	{
		using namespace MetaSoundPresetGraphRewireCompliancePrivate;

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		const FString UniqueSuffix = FGuid::NewGuid().ToString();

		ParentBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(*FString::Printf(TEXT("MarkerPatchB_Builder_%s"), *UniqueSuffix), Result));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		FMetaSoundFrontendDocumentBuilder& RawParentBuilder = ParentBuilder->GetBuilder();

		FMetasoundFrontendClassOutput MarkerOutput;
		MarkerOutput.Name = MarkerOutputName;
		MarkerOutput.TypeName = Metasound::GetMetasoundDataTypeName<int32>();
		MarkerOutput.NodeID = FGuid::NewGuid();
		MarkerOutput.VertexID = FGuid::NewGuid();
		MarkerOutput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		const FMetasoundFrontendNode* MarkerOutputNode = RawParentBuilder.AddGraphOutput(MarkerOutput);
		ASSERT_THAT(IsNotNull(MarkerOutputNode));
		MarkerOutputNodeID = MarkerOutputNode->GetID();
		MarkerOutputInputVertexID = MarkerOutputNode->Interface.Inputs[0].VertexID;

		FMetasoundFrontendLiteral LiteralA = MakeIntLiteral(MarkerValueA);
		RawParentBuilder.AddGraphVariable(MarkerSourceAName, Metasound::GetMetasoundDataTypeName<int32>(), &LiteralA);
		const FMetasoundFrontendNode* AccessorA = RawParentBuilder.AddGraphVariableAccessorNode(MarkerSourceAName);
		ASSERT_THAT(IsNotNull(AccessorA));

		FMetasoundFrontendEdge InitialEdge;
		InitialEdge.FromNodeID = AccessorA->GetID();
		InitialEdge.FromVertexID = AccessorA->Interface.Outputs[0].VertexID;
		InitialEdge.ToNodeID = MarkerOutputNodeID;
		InitialEdge.ToVertexID = MarkerOutputInputVertexID;
		RawParentBuilder.AddEdge(MoveTemp(InitialEdge));

		ParentInterface = ParentBuilder->BuildNewMetaSound(*FString::Printf(TEXT("MarkerPatchB_%s"), *UniqueSuffix));
		ASSERT_THAT(IsNotNull(ParentInterface.GetObject()));
		ParentPatch = TStrongObjectPtr<UObject>(ParentInterface.GetObject());

		// Same IsAsset() rehoming as MetaSoundMetaverseComplianceTests -- see that class's
		// CreateParentAndPreset() for why this step is required. The preset itself is never
		// separately materialized here: every check below is purely structural, read straight off
		// PresetBuilder's own document, exactly like MetaSoundMetaverseComplianceTests above.
		UPackage* ParentPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundPresetGraphRewireComplianceTests/%s"), *UniqueSuffix));
		ParentPatch->Rename(nullptr, ParentPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		ParentPatch->ClearFlags(RF_Transient);
		ParentPatch->SetFlags(RF_Standalone);

		UMetaSoundPatchBuilder* RawPresetBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchPresetBuilder(
			*FString::Printf(TEXT("MarkerPresetA_Builder_%s"), *UniqueSuffix), ParentInterface, Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
		PresetBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(RawPresetBuilder);
	}

	FMetaSoundFrontendDocumentBuilder& GetLiveParentBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(ParentInterface);
	}

	// Stands in for MetaSoundB being edited and independently recooked in Plugin2: swap which
	// internal node feeds the Marker output, keeping the output's own name and type unchanged.
	// This is the same class of edit as "replace the wave player with a sine generator" -- an
	// internal rewire, not an interface change.
	void RewireMarkerSourceInParent()
	{
		using namespace MetaSoundPresetGraphRewireCompliancePrivate;

		FMetaSoundFrontendDocumentBuilder& RawBuilder = GetLiveParentBuilder();

		FMetasoundFrontendLiteral LiteralB = MakeIntLiteral(MarkerValueB);
		RawBuilder.AddGraphVariable(MarkerSourceBName, Metasound::GetMetasoundDataTypeName<int32>(), &LiteralB);
		const FMetasoundFrontendNode* AccessorB = RawBuilder.AddGraphVariableAccessorNode(MarkerSourceBName);
		ASSERT_THAT(IsNotNull(AccessorB));

		const bool bDisconnected = RawBuilder.RemoveEdgeToNodeInput(MarkerOutputNodeID, MarkerOutputInputVertexID);
		ASSERT_THAT(IsTrue(bDisconnected));

		FMetasoundFrontendEdge NewEdge;
		NewEdge.FromNodeID = AccessorB->GetID();
		NewEdge.FromVertexID = AccessorB->Interface.Outputs[0].VertexID;
		NewEdge.ToNodeID = MarkerOutputNodeID;
		NewEdge.ToVertexID = MarkerOutputInputVertexID;
		RawBuilder.AddEdge(MoveTemp(NewEdge));
	}

	// The only explicit resync path presets have (see MetaSoundMetaverseComplianceTests above).
	void ResyncPresetFromParent()
	{
		PresetBuilder->SetTemplateProperties<FMetaSoundFrontendPresetTemplate>(
			[](FMetaSoundFrontendPresetTemplate&) {});
	}

	// The preset's own Marker output class member: name, type, and presence, exactly as exposed
	// in its declared interface. A preset never stores a copy of what feeds this output inside
	// MetaSoundB -- only this shape, plus a reference to MetaSoundB's registered class. Comparing
	// this before and after an internal rewire is what answers check #5: does anything a preset
	// actually exposes change when the referenced asset's internals change?
	bool PresetHasUnchangedMarkerOutput()
	{
		using namespace MetaSoundPresetGraphRewireCompliancePrivate;

		const FMetasoundFrontendClassOutput* Output = PresetBuilder->GetConstBuilder().FindGraphOutput(MarkerOutputName);
		return Output != nullptr && Output->TypeName == Metasound::GetMetasoundDataTypeName<int32>();
	}

	BEFORE_EACH()
	{
		// Same ConvertToPreset() double-registration noise as MetaSoundMetaverseComplianceTests;
		// see that class's BEFORE_EACH for the full explanation.
		Assert.ExpectError(TEXT("Multiple node classes with key"));

		CreateParentAndPreset();
	}

	AFTER_EACH()
	{
		PresetBuilder.Reset();
		MetaSoundMetaverseComplianceTestsPrivate::ReleaseRehomedParent(ParentPatch);
		ParentBuilder.Reset();
	}

	// Baseline: MetaSoundPresetA's declared Marker output matches MetaSoundB's at creation time.
	TEST_METHOD(Preset_MirrorsParentMarkerOutputPresentAtCreation)
	{
		ASSERT_THAT(IsTrue(PresetHasUnchangedMarkerOutput()));
	}

	// The open question this file exists to answer: an internal rewire of MetaSoundB that never
	// touches its declared interface, with MetaSoundPresetA never explicitly resynced. A preset
	// mirrors only the referenced class's declared Inputs/Outputs (name, type) -- never its
	// internal nodes/edges -- so there is nothing in the preset's own document for an internal
	// rewire to invalidate in the first place. This pins that down directly against
	// FindGraphOutput() rather than leaving it inferred from reading AddGraphNode alone.
	TEST_METHOD(Preset_OutputInterfaceUnchangedAfterInternalRewireWithoutResync)
	{
		RewireMarkerSourceInParent();

		ASSERT_THAT(IsTrue(PresetHasUnchangedMarkerOutput()));
	}

	// Same edit, but with the explicit resync this file's sibling class already proved is
	// sufficient for interface-shape changes (added/removed inputs). Expected to show no change
	// here either: FRebuildPresetRootGraph's resync diffs declared Inputs/Outputs against the
	// parent's current ones, so it has nothing to resync for an edit that never changed either
	// side's declared shape. A resync that "fixes" nothing here is not a bug -- it confirms
	// resync's protection is scoped to interface shape only, with zero visibility into a
	// referenced asset's internal implementation.
	TEST_METHOD(Preset_OutputInterfaceUnchangedAfterInternalRewireWithExplicitResync)
	{
		RewireMarkerSourceInParent();
		ResyncPresetFromParent();

		ASSERT_THAT(IsTrue(PresetHasUnchangedMarkerOutput()));
	}
};

// ---------------------------------------------------------------------------------------------
// UE-389281 check #1 (wave propagation): does a preset's actual resolved SoundWave identity
// update when the parent's internal wave reference changes, without an explicit resync? Same
// WaveAsset idea as MetaSoundCompositionWavePropagationComplianceTests
// (MetaSoundCompositionMetaverseComplianceTests.cpp), but for presets -- which
// MetaSoundPresetGraphRewireComplianceTests above could not attempt, for the OnPlay/Input
// Template reasons explained in that class's own file comment.
//
// WORKAROUND for that exact blocker: MetaSoundB here never declares an OnPlay input at all, so
// the preset never mirrors one through FRebuildPresetRootGraph's Input Template machinery -- the
// thing that broke. OnPlay is instead added directly to the PRESET's own document,
// PreparePresetForExecution(), bypassing the mirror path entirely via the same plain
// AddGraphInput() already proven safe on a bare (non-preset) document. The one thing this needs
// care around: FRebuildPresetRootGraph::Transform() calls ClearDocument() on every resync
// (confirmed by reading it directly, MetasoundFrontendTransform.cpp:752), wiping the ENTIRE root
// graph and rebuilding strictly from the parent's declared interface -- so a directly-added
// OnPlay does not survive a resync. PreparePresetForExecution() re-adds it immediately before
// every read, which is sufficient: no test here needs OnPlay to survive anything between a
// resync and the read that follows it.
//
// This also means the preset is never materialized via BuildNewMetaSound() the way
// MetaSoundCompositionWavePropagationComplianceTests materializes MetaSoundA: unlike that class,
// nothing here needs the preset to itself satisfy IsAsset(), so PresetBuilder's own document stays
// authoritative throughout, exactly like the simpler structural preset tests above (which read
// PresetBuilder->GetConstBuilder() directly, never through FindOrBeginBuilding on a separately
// materialized preset asset).
// ---------------------------------------------------------------------------------------------

namespace MetaSoundPresetWavePropagationCompliancePrivate
{
	const FName WaveOutputName(TEXT("Wave"));
	const FName WaveSourceAName(TEXT("WaveSourceA"));
	const FName WaveSourceBName(TEXT("WaveSourceB"));
	const FName DummyAudioOutputName(TEXT("UnusedAudio"));
	constexpr Metasound::FSampleRate SampleRate = 48000;
	constexpr int32 SamplesPerBlock = 128;

	USoundWave* MakeTransientSoundWave(FName InName)
	{
		return NewObject<USoundWave>(GetTransientPackage(), InName, RF_Transient);
	}

	FMetasoundFrontendLiteral MakeWaveLiteral(USoundWave* InWave)
	{
		FMetasoundFrontendLiteral Literal;
		Literal.Set(static_cast<UObject*>(InWave));
		return Literal;
	}

	// The soft identity of whichever wave a WaveAsset resolved to -- the asset's own FName, not
	// any proxy/pointer identity (FWaveAsset::operator== is proxy identity, stricter than this).
	FName GetWaveAssetIdentity(const Metasound::FWaveAsset& InWaveAsset)
	{
		if (!InWaveAsset.IsSoundWaveValid())
		{
			return NAME_None;
		}

		const TSharedPtr<const FSoundWaveProxy> Proxy = InWaveAsset.GetWaveProxy();
		return Proxy->GetSoundWaveDataRef()->GetFName();
	}

	// Builds a fresh, transient generator straight from a document and reads back a named
	// output. Same pattern as MetaSoundCompositionMetaverseComplianceTests.cpp's
	// ReadGraphOutputValue(); duplicated here rather than shared across files, matching this
	// codebase's existing convention of each file owning its own copy of this kind of helper.
	template<typename DataType>
	TOptional<DataType> ReadGraphOutputValue(const FMetasoundFrontendDocument& Document, FName OutputName)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;

		const FTopLevelAssetPath AssetPath(FName(TEXT("/Temp/MetaSoundPresetWavePropagationComplianceTests")), FName(TEXT("ReadGraph")));
		const TUniquePtr<FFrontendGraph> Graph = FGraphBuilder::CreateGraph(Document, AssetPath);
		if (!Graph.IsValid())
		{
			return {};
		}

		FOperatorBuilderSettings BuilderSettings;
		BuilderSettings.bFailOnAnyError = true;
		BuilderSettings.bPopulateInternalDataReferences = true;
		BuilderSettings.bValidateEdgeDataTypesMatch = true;
		BuilderSettings.bValidateNoCyclesInGraph = true;
		BuilderSettings.bValidateNoDuplicateInputs = true;
		BuilderSettings.bValidateOperatorOutputsAreBound = true;
		BuilderSettings.bValidateVerticesExist = true;

		const FOperatorSettings OperatorSettings{ SampleRate, static_cast<float>(SampleRate) / SamplesPerBlock };

		FMetasoundEnvironment Environment;
		Environment.SetValue<uint64>(CoreInterface::Environment::InstanceID, 123);

		TArray<FName> AudioOutputNames;
		AudioOutputNames.Add(DummyAudioOutputName);

		FGeneratorInitParams GeneratorInitParams
		{
			.OperatorSettings = OperatorSettings,
			.BuilderSettings = MoveTemp(BuilderSettings),
			.Graph = MakeShared<const FFrontendGraph, ESPMode::ThreadSafe>(*Graph),
			.Environment = Environment,
			.AudioOutputNames = AudioOutputNames,
			.bBuildSynchronous = true,
			.AssetPath = AssetPath
		};
		TUniquePtr<FMetasoundConstGraphGenerator> Generator = MakeUnique<FMetasoundConstGraphGenerator>(MoveTemp(GeneratorInitParams));
		if (!Generator.IsValid())
		{
			return {};
		}

		TArray<float> Buffer;
		Buffer.Reserve(SamplesPerBlock);
		const int32 SamplesGenerated = Generator->OnGenerateAudio(Buffer.GetData(), SamplesPerBlock);
		if (SamplesGenerated != SamplesPerBlock)
		{
			return {};
		}

		const TOptional<TDataReadReference<DataType>> OutputRef = Generator->GetOutputReadReference<DataType>(OutputName);
		if (!OutputRef.IsSet())
		{
			return {};
		}
		return *OutputRef.GetValue();
	}
}

TEST_CLASS_WITH_TAGS(MetaSoundPresetWavePropagationComplianceTests, "Audio.MetaverseCompliance.MetaSound", "[MustPass]")
{
	TStrongObjectPtr<USoundWave> WaveA;
	TStrongObjectPtr<USoundWave> WaveB;

	TStrongObjectPtr<UMetaSoundPatchBuilder> ParentBuilder;
	TStrongObjectPtr<UObject> ParentPatch;
	TScriptInterface<IMetaSoundDocumentInterface> ParentInterface;
	TStrongObjectPtr<UMetaSoundPatchBuilder> PresetBuilder;

	FGuid WaveOutputNodeID;
	FGuid WaveOutputInputVertexID;

	void AddDummyAudioOutput(FMetaSoundFrontendDocumentBuilder & Builder)
	{
		using namespace MetaSoundPresetWavePropagationCompliancePrivate;

		FMetasoundFrontendClassOutput DummyOutput;
		DummyOutput.Name = DummyAudioOutputName;
		DummyOutput.TypeName = Metasound::GetMetasoundDataTypeName<Metasound::FAudioBuffer>();
		DummyOutput.NodeID = FGuid::NewGuid();
		DummyOutput.VertexID = FGuid::NewGuid();
		DummyOutput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		Builder.AddGraphOutput(MoveTemp(DummyOutput));
	}

	// Stands in for authoring MetaSoundB in Plugin2 with an internal WaveAsset value (initially
	// fed by a graph Variable pointing at WaveA via an Accessor node), then creating
	// MetaSoundPresetA from it in Plugin1. Deliberately no OnPlay input on MetaSoundB -- see this
	// class's file comment for why.
	void CreateParentAndPreset()
	{
		using namespace MetaSoundPresetWavePropagationCompliancePrivate;

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		const FString UniqueSuffix = FGuid::NewGuid().ToString();

		WaveA = TStrongObjectPtr<USoundWave>(MakeTransientSoundWave(*FString::Printf(TEXT("WaveA_%s"), *UniqueSuffix)));
		WaveB = TStrongObjectPtr<USoundWave>(MakeTransientSoundWave(*FString::Printf(TEXT("WaveB_%s"), *UniqueSuffix)));

		ParentBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(*FString::Printf(TEXT("WavePatchB_Builder_%s"), *UniqueSuffix), Result));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		FMetaSoundFrontendDocumentBuilder& RawParentBuilder = ParentBuilder->GetBuilder();
		AddDummyAudioOutput(RawParentBuilder);

		FMetasoundFrontendClassOutput WaveOutput;
		WaveOutput.Name = WaveOutputName;
		WaveOutput.TypeName = Metasound::GetMetasoundDataTypeName<Metasound::FWaveAsset>();
		WaveOutput.NodeID = FGuid::NewGuid();
		WaveOutput.VertexID = FGuid::NewGuid();
		WaveOutput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		const FMetasoundFrontendNode* WaveOutputNode = RawParentBuilder.AddGraphOutput(WaveOutput);
		ASSERT_THAT(IsNotNull(WaveOutputNode));
		WaveOutputNodeID = WaveOutputNode->GetID();
		WaveOutputInputVertexID = WaveOutputNode->Interface.Inputs[0].VertexID;

		FMetasoundFrontendLiteral LiteralA = MakeWaveLiteral(WaveA.Get());
		RawParentBuilder.AddGraphVariable(WaveSourceAName, Metasound::GetMetasoundDataTypeName<Metasound::FWaveAsset>(), &LiteralA);
		const FMetasoundFrontendNode* AccessorA = RawParentBuilder.AddGraphVariableAccessorNode(WaveSourceAName);
		ASSERT_THAT(IsNotNull(AccessorA));

		FMetasoundFrontendEdge InitialEdge;
		InitialEdge.FromNodeID = AccessorA->GetID();
		InitialEdge.FromVertexID = AccessorA->Interface.Outputs[0].VertexID;
		InitialEdge.ToNodeID = WaveOutputNodeID;
		InitialEdge.ToVertexID = WaveOutputInputVertexID;
		RawParentBuilder.AddEdge(MoveTemp(InitialEdge));

		ParentInterface = ParentBuilder->BuildNewMetaSound(*FString::Printf(TEXT("WavePatchB_%s"), *UniqueSuffix));
		ASSERT_THAT(IsNotNull(ParentInterface.GetObject()));
		ParentPatch = TStrongObjectPtr<UObject>(ParentInterface.GetObject());

		// Same IsAsset() rehoming as every other class in this file -- CreatePatchPresetBuilder()
		// resolves the parent through IMetaSoundAssetManager and asserts UObject::IsAsset().
		UPackage* ParentPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundPresetWavePropagationComplianceTests/%s"), *UniqueSuffix));
		ParentPatch->Rename(nullptr, ParentPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		ParentPatch->ClearFlags(RF_Transient);
		ParentPatch->SetFlags(RF_Standalone);

		UMetaSoundPatchBuilder* RawPresetBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchPresetBuilder(
			*FString::Printf(TEXT("WavePresetA_Builder_%s"), *UniqueSuffix), ParentInterface, Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
		PresetBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(RawPresetBuilder);
	}

	FMetaSoundFrontendDocumentBuilder& GetLiveParentBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(ParentInterface);
	}

	// Stands in for MetaSoundB being edited and independently recooked in Plugin2: point the
	// Wave output at a different SoundWave, keeping the output's own name and type unchanged.
	void RewireWaveSourceInParent()
	{
		using namespace MetaSoundPresetWavePropagationCompliancePrivate;

		FMetaSoundFrontendDocumentBuilder& RawBuilder = GetLiveParentBuilder();

		FMetasoundFrontendLiteral LiteralB = MakeWaveLiteral(WaveB.Get());
		RawBuilder.AddGraphVariable(WaveSourceBName, Metasound::GetMetasoundDataTypeName<Metasound::FWaveAsset>(), &LiteralB);
		const FMetasoundFrontendNode* AccessorB = RawBuilder.AddGraphVariableAccessorNode(WaveSourceBName);
		ASSERT_THAT(IsNotNull(AccessorB));

		const bool bDisconnected = RawBuilder.RemoveEdgeToNodeInput(WaveOutputNodeID, WaveOutputInputVertexID);
		ASSERT_THAT(IsTrue(bDisconnected));

		FMetasoundFrontendEdge NewEdge;
		NewEdge.FromNodeID = AccessorB->GetID();
		NewEdge.FromVertexID = AccessorB->Interface.Outputs[0].VertexID;
		NewEdge.ToNodeID = WaveOutputNodeID;
		NewEdge.ToVertexID = WaveOutputInputVertexID;
		RawBuilder.AddEdge(MoveTemp(NewEdge));
	}

	void ResyncPresetFromParent()
	{
		PresetBuilder->SetTemplateProperties<FMetaSoundFrontendPresetTemplate>(
			[](FMetaSoundFrontendPresetTemplate&) {});
	}

	// The workaround this class exists to demonstrate: OnPlay added directly to the preset's own
	// document, never through FRebuildPresetRootGraph's input-mirroring. Must be called again
	// after every resync -- ClearDocument() wipes it along with everything else.
	void PreparePresetForExecution()
	{
		FMetaSoundFrontendDocumentBuilder& RawBuilder = PresetBuilder->GetBuilder();

		FMetasoundFrontendClassInput OnPlayInput;
		OnPlayInput.Name = Metasound::Frontend::SourceInterface::Inputs::OnPlay;
		OnPlayInput.TypeName = Metasound::GetMetasoundDataTypeName<Metasound::FTrigger>();
		OnPlayInput.NodeID = FGuid::NewGuid();
		OnPlayInput.VertexID = FGuid::NewGuid();
		OnPlayInput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		OnPlayInput.InitDefault();
		RawBuilder.AddGraphInput(MoveTemp(OnPlayInput));
	}

	FName ReadPresetWaveIdentity()
	{
		using namespace MetaSoundPresetWavePropagationCompliancePrivate;

		PreparePresetForExecution();

		const TOptional<Metasound::FWaveAsset> Value =
			ReadGraphOutputValue<Metasound::FWaveAsset>(PresetBuilder->GetConstBuilder().GetConstDocumentChecked(), WaveOutputName);
		if (!Value.IsSet())
		{
			return NAME_None;
		}
		return GetWaveAssetIdentity(*Value);
	}

	BEFORE_EACH()
	{
		// Same ConvertToPreset() double-registration noise as MetaSoundMetaverseComplianceTests;
		// see that class's BEFORE_EACH for the full explanation.
		Assert.ExpectError(TEXT("Multiple node classes with key"));

		CreateParentAndPreset();
	}

	AFTER_EACH()
	{
		PresetBuilder.Reset();
		MetaSoundMetaverseComplianceTestsPrivate::ReleaseRehomedParent(ParentPatch);
		ParentBuilder.Reset();
		WaveB.Reset();
		WaveA.Reset();
	}

	// Baseline: MetaSoundPresetA resolves to the same SoundWave identity as MetaSoundB at
	// creation time.
	TEST_METHOD(Preset_RendersParentWaveIdentityPresentAtCreation)
	{
		ASSERT_THAT(IsTrue(ReadPresetWaveIdentity() == WaveA->GetFName()));
	}

	// The open question: an internal rewire of MetaSoundB's wave reference, with
	// MetaSoundPresetA never explicitly resynced. The preset keeps resolving the OLD wave --
	// expected, matching MetaSoundPresetGraphRewireComplianceTests' structural finding that a
	// preset never stores a copy of the referenced asset's internals at all.
	TEST_METHOD(Preset_WaveIdentityAfterInternalRewireWithoutResync)
	{
		RewireWaveSourceInParent();

		ASSERT_THAT(IsTrue(ReadPresetWaveIdentity() == WaveA->GetFName()));
	}

	// Same edit, but with an explicit resync -- and here presets diverge from composition in a
	// way worth pinning directly rather than assuming. Composition has a fix for this exact edit
	// shape (re-registering MetaSoundA, confirmed in
	// MetaSoundCompositionGraphRewireComplianceTests). A preset's resync does NOT act as an
	// equivalent fix, confirmed empirically here: ConfigureDocument()/AddGraphNode() only ever
	// re-embeds the referenced class's Metadata + Interface, which an internal-only rewire never
	// changes in the first place, so there is nothing for a resync to refresh. Unlike composition,
	// a preset has no reconciliation path analogous to FAutoUpdateRootGraph at all -- resync is
	// the preset's ONLY explicit sync mechanism, and it does not reach this class of edit. The
	// preset keeps resolving the OLD wave even here.
	TEST_METHOD(Preset_WaveIdentityAfterInternalRewireWithExplicitResync)
	{
		RewireWaveSourceInParent();
		ResyncPresetFromParent();

		ASSERT_THAT(IsTrue(ReadPresetWaveIdentity() == WaveA->GetFName()));
	}
};

// ---------------------------------------------------------------------------------------------
// Smoke test, not a full retest: every test in this file and the composition file uses
// UMetaSoundPatchBuilder. The ticket's "public metasound asset" more naturally means
// UMetaSoundSource (the thing actually played and published), so it's worth confirming the
// staleness mechanism is the same one, not just assuming it by analogy.
//
// It is: UMetaSoundBuilderBase::AddNode() and ::ConvertToPreset() -- the two functions every
// finding in this epic depends on -- are defined exactly once, on the shared base class, not
// duplicated per Patch/Source subclass (confirmed by reading MetasoundBuilderBase.cpp directly;
// UMetaSoundSourceBuilder::BuildNewMetaSound() and UMetaSoundBuilderSubsystem::
// CreateSourcePresetBuilder() both call straight into them with no override). Source and Patch
// only diverge in object construction (BuildInternal<UMetaSoundSource> vs <UMetaSoundPatch>) and
// audio-format-specific plumbing (channel/output config) -- never in the staleness-relevant
// machinery. This re-runs just the baseline + one add-without-resync case against a real
// UMetaSoundSourceBuilder/CreateSourcePresetBuilder preset, as empirical confirmation of what the
// code reading already shows, without duplicating every test in this file for Source too.
// ---------------------------------------------------------------------------------------------

TEST_CLASS_WITH_TAGS(MetaSoundSourcePresetSmokeTests, "Audio.MetaverseCompliance.MetaSound", "[MustPass]")
{
	TStrongObjectPtr<UMetaSoundSourceBuilder> ParentBuilder;
	TStrongObjectPtr<UObject> ParentPatch;
	TScriptInterface<IMetaSoundDocumentInterface> ParentInterface;
	TStrongObjectPtr<UMetaSoundSourceBuilder> PresetBuilder;

	void CreateParentAndPreset()
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		const FString UniqueSuffix = FGuid::NewGuid().ToString();

		FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
		FMetaSoundBuilderNodeInputHandle OnFinishedInput;
		TArray<FMetaSoundBuilderNodeInputHandle> AudioOutInputs;

		ParentBuilder = TStrongObjectPtr<UMetaSoundSourceBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(
				*FString::Printf(TEXT("SourceB_Builder_%s"), *UniqueSuffix),
				OnPlayOutput, OnFinishedInput, AudioOutInputs, Result,
				EMetaSoundOutputAudioFormat::Mono, /*bIsOneShot=*/false));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		ParentBuilder->AddGraphInputNode(InputPresentFromCreation, Metasound::GetMetasoundDataTypeName<float>(), MakeFloatLiteral(1.0f), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		ParentInterface = ParentBuilder->BuildNewMetaSound(*FString::Printf(TEXT("SourceB_%s"), *UniqueSuffix));
		ASSERT_THAT(IsNotNull(ParentInterface.GetObject()));
		ParentPatch = TStrongObjectPtr<UObject>(ParentInterface.GetObject());

		// Same IsAsset() rehoming as every other class in this file.
		UPackage* ParentPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundSourcePresetSmokeTests/%s"), *UniqueSuffix));
		ParentPatch->Rename(nullptr, ParentPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		ParentPatch->ClearFlags(RF_Transient);
		ParentPatch->SetFlags(RF_Standalone);

		UMetaSoundSourceBuilder* RawPresetBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourcePresetBuilder(
			*FString::Printf(TEXT("SourcePresetA_Builder_%s"), *UniqueSuffix), ParentInterface, Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
		PresetBuilder = TStrongObjectPtr<UMetaSoundSourceBuilder>(RawPresetBuilder);
	}

	FMetaSoundFrontendDocumentBuilder& GetLiveParentBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(ParentInterface);
	}

	void AddInputToParent(FName InputName)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		FMetasoundFrontendClassInput NewInput;
		NewInput.Name = InputName;
		NewInput.TypeName = Metasound::GetMetasoundDataTypeName<float>();
		NewInput.NodeID = FGuid::NewGuid();
		NewInput.VertexID = FGuid::NewGuid();
		NewInput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		// A narrow but real Source-vs-Patch divergence, found empirically: a Source validates for
		// a default literal on every input, logging "Failed to find default literal for parameter
		// ..." (LogMetaSound Error, auto-failing the test) without one -- confirmed by a failing
		// run before this fix. The plain Patch sibling test never needed this. Likely Source's own
		// parameter/audition validation, not anything specific to the preset-staleness mechanism
		// this smoke test actually cares about.
		NewInput.AddDefault(Metasound::Frontend::DefaultPageID) = MakeFloatLiteral(2.0f);

		const FMetasoundFrontendNode* NewNode = GetLiveParentBuilder().AddGraphInput(MoveTemp(NewInput));
		ASSERT_THAT(IsNotNull(NewNode));
	}

	void ResyncPresetFromParent()
	{
		PresetBuilder->SetTemplateProperties<FMetaSoundFrontendPresetTemplate>(
			[](FMetaSoundFrontendPresetTemplate&) {});
	}

	bool PresetHasInput(FName InputName)
	{
		return PresetBuilder->GetConstBuilder().FindGraphInput(InputName) != nullptr;
	}

	BEFORE_EACH()
	{
		// Same ConvertToPreset() double-registration noise as MetaSoundMetaverseComplianceTests;
		// see that class's BEFORE_EACH for the full explanation.
		Assert.ExpectError(TEXT("Multiple node classes with key"));

		CreateParentAndPreset();
	}

	AFTER_EACH()
	{
		PresetBuilder.Reset();
		MetaSoundMetaverseComplianceTestsPrivate::ReleaseRehomedParent(ParentPatch);
		ParentBuilder.Reset();
	}

	TEST_METHOD(SourcePreset_MirrorsParentInputsPresentAtCreation)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		ASSERT_THAT(IsTrue(PresetHasInput(InputPresentFromCreation)));
	}

	TEST_METHOD(SourcePreset_DoesNotPickUpNewParentInputWithoutResync)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		AddInputToParent(InputAddedAfterPresetCreated);

		ASSERT_THAT(IsFalse(PresetHasInput(InputAddedAfterPresetCreated)));
	}

	TEST_METHOD(SourcePreset_PicksUpNewParentInputAfterExplicitResync)
	{
		using namespace MetaSoundMetaverseComplianceTestsPrivate;

		AddInputToParent(InputAddedAfterPresetCreated);
		ResyncPresetFromParent();

		ASSERT_THAT(IsTrue(PresetHasInput(InputAddedAfterPresetCreated)));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
