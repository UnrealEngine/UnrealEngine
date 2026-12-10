// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Runtime-correctness consequences of metaverse compliance for MetaSound composition (UE-389282):
// a MetaSound patch (MetaSoundPatchB) used as a plain NODE inside another MetaSound's graph
// (MetaSoundA), as opposed to MetaSoundPresetA's preset relationship to its parent, covered in
// MetaSoundMetaverseComplianceTests.cpp (UE-389281).
//
// CONFIRMED SHARED MECHANISM: composition and presets are NOT different code paths at the storage
// level. UMetaSoundBuilderBase::AddNode() (the composition call) and
// FRebuildPresetRootGraph::Transform() (the preset call) both route through the identical
// FMetaSoundFrontendDocumentBuilder::AddGraphNode(), which slices the referenced class down to
// Metadata + Interface only, explicitly stripping its internal Nodes/Edges. Both embed that frozen
// snapshot as a dependency, and both resolve the referenced class's actual DSP factory live, by
// name, at operator-build time via CreateExternalNode() -- so both share the same fundamental
// shape of staleness risk.
//
// THE ONE REAL DIFFERENCE: composition benefits from FAutoUpdateRootGraph, which presets' own
// exposed interface does not. It scans every External-type node (this covers composed nodes, and
// also covers a preset's single internal node that wraps its parent) and diffs its frozen interface
// against the LIVE registry entry for the referenced class -- a genuine, unversioned interface
// diff, not a version-bump check -- resyncing the node's pins if they've drifted. This runs inside
// FMetasoundAssetBase::UpdateAndRegisterForExecution() (bAutoUpdate defaults true), which fires on
// next registration of the OWNING asset (MetaSoundA): first play, re-save, or opening it in the
// MetaSound editor. It does NOT run on a plain load, and -- the part that matters most for
// compliance -- it is entirely WITH_EDITORONLY_DATA and does not exist in a cooked build.
//
// WHAT THIS MEANS FOR READING UE-389282's "loaded from source" vs "cooked" legs: a composed node
// can appear to correctly pick up a change to MetaSoundPatchB during an ordinary in-editor test
// session, purely because touching MetaSoundA (playing it, re-saving it, opening it) triggers this
// resync -- while the identical scenario with Plugin2 cooked would show no propagation at all,
// since this reconciliation path is compiled out of cooked content. A clean result on the
// "loaded from source" leg does not by itself demonstrate compliance.
//
// SCOPE: structural interface (adding/removing an input), matching
// MetaSoundMetaverseComplianceTests.cpp, PLUS -- unlike that file -- two checks that actually
// execute a built generator: check #4 (an internal rewire of the parent that never touches its
// declared interface) and the wave-propagation check (does a composed node's actual resolved
// SoundWave identity update). The preset file settled for structural checks on both of these
// because FRebuildPresetRootGraph wraps every mirrored input in an editor-only "Input Template"
// node whose interface-override mechanism didn't survive that file's test-construction sequence
// (see its own file comment for the full chain). Composition never hits that: AddNode() routes
// straight through FMetaSoundFrontendDocumentBuilder::AddGraphNode() with no
// FRebuildPresetRootGraph involvement at all, so the composing graph's own OnPlay/dummy-audio-
// output plumbing (required by any generator build, Source or not) is never mirrored through a
// template node the way a preset's inputs are. This file does not attempt a real cross-plugin
// cook or a cooked build; everything here is transient, in-memory, editor-context, same precedent
// as the preset file and AudioMetaverseComplianceTests.cpp (CL-58938431).

// Editor only, and not optional: FindOrBeginBuilding does not exist in a non-editor build, so
// without this gate the cooked client fails to compile.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"
#include "CoreMinimal.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "Metasound.h"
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
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundGenerator.h"
#include "MetasoundOperatorBuilder.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundTrigger.h"
#include "MetasoundWave.h"
#include "Sound/SoundWave.h"
#include "UObject/StrongObjectPtr.h"

namespace MetaSoundCompositionMetaverseComplianceTestsPrivate
{
	const FName InputPresentFromCreation(TEXT("PresentFromCreation"));
	const FName InputAddedAfterComposed(TEXT("AddedAfterComposed"));

	FMetasoundFrontendLiteral MakeFloatLiteral(float InValue)
	{
		FMetasoundFrontendLiteral Literal;
		Literal.Set(InValue);
		return Literal;
	}
}

TEST_CLASS_WITH_TAGS(MetaSoundCompositionMetaverseComplianceTests, "Audio.MetaverseCompliance.MetaSound", "[MustPass]")
{
	TStrongObjectPtr<UMetaSoundPatchBuilder> ParentBuilder;
	TStrongObjectPtr<UObject> ParentPatch;
	TScriptInterface<IMetaSoundDocumentInterface> ParentInterface;

	TStrongObjectPtr<UMetaSoundPatchBuilder> ComposingBuilder;
	TStrongObjectPtr<UObject> ComposingPatch;
	TScriptInterface<IMetaSoundDocumentInterface> ComposingInterface;
	FMetaSoundNodeHandle ComposedNodeHandle;

	// Stands in for authoring MetaSoundPatchB in Plugin2 (one input), then using it as a node
	// inside MetaSoundA's graph in Plugin1 -- composition, not a preset relationship.
	void CreateParentAndComposingGraph()
	{
		using namespace MetaSoundCompositionMetaverseComplianceTestsPrivate;

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		const FString UniqueSuffix = FGuid::NewGuid().ToString();

		ParentBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(*FString::Printf(TEXT("MetaSoundPatchB_Builder_%s"), *UniqueSuffix), Result));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		ParentBuilder->AddGraphInputNode(InputPresentFromCreation, Metasound::GetMetasoundDataTypeName<float>(), MakeFloatLiteral(1.0f), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		ParentInterface = ParentBuilder->BuildNewMetaSound(*FString::Printf(TEXT("MetaSoundPatchB_%s"), *UniqueSuffix));
		ASSERT_THAT(IsNotNull(ParentInterface.GetObject()));
		ParentPatch = TStrongObjectPtr<UObject>(ParentInterface.GetObject());

		// AddNode() itself does NOT require MetaSoundPatchB to satisfy IsAsset() -- its only
		// transient-reference guard, "!NodeClassObject->IsAsset() &&
		// Builder.CastDocumentObjectChecked<UObject>().IsAsset()" (MetasoundBuilderBase.cpp), only
		// rejects a transient reference if THIS document (MetaSoundA) is already an asset itself,
		// which it isn't yet at this point. AddNode() also requires the Referenceable access flag,
		// but EMetasoundFrontendClassAccessFlags::Default already is Referenceable, so a freshly
		// built patch qualifies with no extra step.
		//
		// This rehome is still required, though: GetLiveParentBuilder() (used by every mutation
		// below) calls IDocumentBuilderRegistry::FindOrBeginBuilding() directly, which asserts
		// UObject::IsAsset() unconditionally regardless of caller context -- confirmed by a crash
		// here before this fix was added. Same treatment as the preset test's parent: UObject::
		// IsAsset() (Obj.cpp) requires both no RF_Transient AND an outer package that isn't
		// GetTransientPackage(), which is what BuildNewMetaSound() produces by default.
		UPackage* ParentPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundCompositionMetaverseComplianceTests/%s"), *UniqueSuffix));
		ParentPatch->Rename(nullptr, ParentPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		ParentPatch->ClearFlags(RF_Transient);
		ParentPatch->SetFlags(RF_Standalone);

		// BuildNewMetaSound()'s initial registration (bAddToRegistry defaults true) records
		// MetaSoundPatchB's asset path with the asset manager BEFORE the rename above -- a plain
		// UObject::Rename() doesn't know to update that record. Left alone, composing MetaSoundA
		// against this stale path later fails to resolve the dependency entirely ("Failed to load
		// referenced asset .../MetaSoundPatchB_... from asset .../MetaSoundA_...", confirmed by a
		// failing run before this fix), which silently breaks every assertion downstream, not just
		// the ones this file is actually testing. (Presets don't need this: a preset's parent
		// resolves through the live TScriptInterface directly, never through this path-keyed
		// lookup.) Unregistering before re-registering -- rather than just re-registering on top,
		// which is what MetaSoundA's own re-registration below does deliberately -- avoids a
		// second "Multiple node classes with key ... registered" collision here: this one is pure
		// setup plumbing, not something worth asserting test behavior around.
		if (UMetaSoundPatch* ParentPatchTyped = Cast<UMetaSoundPatch>(ParentPatch.Get()))
		{
			ParentPatchTyped->UnregisterGraphWithFrontend();
			Metasound::Frontend::FMetaSoundAssetRegistrationOptions RegOptions;
			ParentPatchTyped->UpdateAndRegisterForExecution(RegOptions);
		}

		ComposingBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(*FString::Printf(TEXT("MetaSoundA_Builder_%s"), *UniqueSuffix), Result));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		ComposedNodeHandle = ComposingBuilder->AddNode(ParentInterface, Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		ComposingInterface = ComposingBuilder->BuildNewMetaSound(*FString::Printf(TEXT("MetaSoundA_%s"), *UniqueSuffix));
		ASSERT_THAT(IsNotNull(ComposingInterface.GetObject()));
		ComposingPatch = TStrongObjectPtr<UObject>(ComposingInterface.GetObject());

		// MetaSoundA needs the identical IsAsset() treatment as MetaSoundPatchB above: every query
		// in this file goes through GetLiveComposingBuilder() -> FindOrBeginBuilding(), which
		// asserts IsAsset() on its argument the same way it does for the parent. Confirmed by a
		// second crash, in ComposedNodeHasInput() this time, before this fix was added.
		UPackage* ComposingPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundCompositionMetaverseComplianceTests/%s_A"), *UniqueSuffix));
		ComposingPatch->Rename(nullptr, ComposingPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		ComposingPatch->ClearFlags(RF_Transient);
		ComposingPatch->SetFlags(RF_Standalone);

		if (UMetaSoundPatch* ComposingPatchTyped = Cast<UMetaSoundPatch>(ComposingPatch.Get()))
		{
			ComposingPatchTyped->UnregisterGraphWithFrontend();
			Metasound::Frontend::FMetaSoundAssetRegistrationOptions RegOptions;
			ComposingPatchTyped->UpdateAndRegisterForExecution(RegOptions);
		}
	}

	// Same reasoning as the preset test's GetLiveParentBuilder(): ParentBuilder's own document
	// diverges from MetaSoundPatchB's live document once BuildNewMetaSound() materializes it.
	// Mutations must go through the canonical registry builder -- the same accessor
	// FAutoUpdateRootGraph reads from -- or they silently land on a copy nothing else ever sees.
	FMetaSoundFrontendDocumentBuilder& GetLiveParentBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(ParentInterface);
	}

	FMetaSoundFrontendDocumentBuilder& GetLiveComposingBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(ComposingInterface);
	}

	// Stands in for MetaSoundPatchB being edited and independently recooked in Plugin2.
	// MetaSoundA is untouched, exactly as it would be in the real cross-plugin flow.
	void AddInputToParent(FName InputName)
	{
		using namespace MetaSoundCompositionMetaverseComplianceTestsPrivate;

		FMetasoundFrontendClassInput NewInput;
		NewInput.Name = InputName;
		NewInput.TypeName = Metasound::GetMetasoundDataTypeName<float>();
		NewInput.NodeID = FGuid::NewGuid();
		NewInput.VertexID = FGuid::NewGuid();
		NewInput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		// Required for composition specifically: FAutoUpdateRootGraph's resync (triggered by
		// ReregisterComposingGraph) looks up a default literal for any input it hasn't seen before
		// via FindPreferredPage(InNodeClassInput.GetDefaults(), ...) and ensures on finding one
		// (MetasoundFrontendGraphBuilder.cpp:96) -- confirmed by a failing ensure before this fix.
		// The preset test's sibling helper doesn't need this because it never exercises that sync
		// path; composition's does.
		NewInput.AddDefault(Metasound::Frontend::DefaultPageID) = MakeFloatLiteral(2.0f);

		const FMetasoundFrontendNode* NewNode = GetLiveParentBuilder().AddGraphInput(MoveTemp(NewInput));
		ASSERT_THAT(IsNotNull(NewNode));
	}

	void RemoveInputFromParent(FName InputName)
	{
		const bool bRemoved = GetLiveParentBuilder().RemoveGraphInput(InputName);
		ASSERT_THAT(IsTrue(bRemoved));
	}

	// Stands in for Plugin2's recooked MetaSoundPatchB being loaded and registered on its own,
	// independently of MetaSoundA. Builder edits to MetaSoundPatchB never reach the node class
	// registry until it is re-registered, and FAutoUpdateRootGraph diffs against the registry,
	// not against MetaSoundPatchB's live document.
	//
	// The wait is required: graph registration is published asynchronously, and a registry lookup
	// only waits for pending registration when it misses. MetaSoundPatchB's class key does not
	// change across these edits, so until the async task runs, a lookup hits the pre-edit entry
	// and the composed node silently fails to update (UE-412988).
	void ReregisterParentGraph()
	{
		using namespace Metasound::Frontend;

		UMetaSoundPatch* ParentPatchTyped = Cast<UMetaSoundPatch>(ParentPatch.Get());
		ASSERT_THAT(IsNotNull(ParentPatchTyped));

		FMetaSoundAssetRegistrationOptions RegOptions;
		RegOptions.bForceReregister = true;
		ParentPatchTyped->UpdateAndRegisterForExecution(RegOptions);

		INodeClassRegistry::GetChecked().WaitForAsyncGraphRegistration(ParentPatchTyped->GetGraphRegistryKey());
	}

	// The mechanism that makes the node representing MetaSoundPatchB inside MetaSoundA's graph
	// look at MetaSoundPatchB again: FAutoUpdateRootGraph, triggered by re-registering MetaSoundA.
	// Unlike the preset test's ResyncPresetFromParent() (an explicit, direct API call), this is
	// what happens incidentally whenever MetaSoundA is opened or edited in the MetaSound editor
	// (FGraphBuilder::RegisterGraphWithFrontend forces re-registration). Playing an
	// already-registered MetaSoundA does not trigger it: play-time registration does not force
	// and early-outs. It does not run in a cooked build at all.
	//
	// bForceReregister is required because MetaSoundA is already registered from setup, and
	// auto-update only runs on a forced or first registration. Dependencies are not re-registered
	// here: propagating MetaSoundPatchB's edit is ReregisterParentGraph()'s job, and re-registering
	// it again from this call would queue a new async registration and reopen the stale-read
	// window that function waits out.
	void ReregisterComposingGraph()
	{
		using namespace Metasound::Frontend;

		UMetaSoundPatch* ComposingPatchTyped = Cast<UMetaSoundPatch>(ComposingPatch.Get());
		ASSERT_THAT(IsNotNull(ComposingPatchTyped));

		FMetaSoundAssetRegistrationOptions RegOptions;
		RegOptions.bForceReregister = true;
		RegOptions.bRegisterDependencies = false;
		ComposingPatchTyped->UpdateAndRegisterForExecution(RegOptions);
	}

	bool ComposedNodeHasInput(FName InputName)
	{
		const FMetasoundFrontendNode* Node = GetLiveComposingBuilder().FindNode(ComposedNodeHandle.NodeID);
		if (!Node)
		{
			return false;
		}

		return Node->Interface.Inputs.ContainsByPredicate([InputName](const FMetasoundFrontendVertex& Vertex)
		{
			return Vertex.Name == InputName;
		});
	}

	// Third category, same as the preset file's sibling test: MetaSoundPatchB's declared
	// interface shape never changes -- only the DEFAULT VALUE on an existing, unchanged input
	// changes. Confirmed empirically (see ComposedNode_ChangedParentDefaultAfterReregistration's
	// own comment for the correction and why): despite FAutoUpdateRootGraph's diff being named
	// around interface SHAPE (HasInterfaceUpdate/DiffAgainstRegistryInterface), a default-value
	// change on an existing input behaves like add/remove -- reregistration genuinely fixes it,
	// unlike an internal rewire, which nothing fixes.
	void ChangeParentInputDefault(FName InputName, float NewValue)
	{
		FMetasoundFrontendLiteral NewLiteral;
		NewLiteral.Set(NewValue);
		const bool bChanged = GetLiveParentBuilder().SetGraphInputDefault(InputName, MoveTemp(NewLiteral));
		ASSERT_THAT(IsTrue(bChanged));
	}

	TOptional<float> GetComposedNodeInputDefault(FName InputName)
	{
		const TArray<FMetasoundFrontendClassInputDefault>* Defaults =
			GetLiveComposingBuilder().FindNodeClassInputDefaults(ComposedNodeHandle.NodeID, InputName);
		if (!Defaults)
		{
			return {};
		}

		const FMetasoundFrontendClassInputDefault* Default = Defaults->FindByPredicate(
			[](const FMetasoundFrontendClassInputDefault& InDefault)
		{
			return InDefault.PageID == Metasound::Frontend::DefaultPageID;
		});
		if (!Default)
		{
			return {};
		}

		float Value = 0.0f;
		if (!Default->Literal.TryGet(Value))
		{
			return {};
		}
		return Value;
	}

	BEFORE_EACH()
	{
		// Unlike the sibling preset test, this file does NOT need an Assert.ExpectError() for
		// "Multiple node classes with key ... registered" here. That collision is specific to
		// ConvertToPreset()'s particular re-registration of an already-registered parent; a plain
		// UpdateAndRegisterForExecution() call on the same typed object (what both the setup fix
		// below and ReregisterComposingGraph() do) does not reproduce it -- confirmed empirically:
		// adding this expectation here caused every test to fail instead, on "expected ... but it
		// was found 0 time(s)."
		CreateParentAndComposingGraph();
	}

	AFTER_EACH()
	{
		ComposingPatch.Reset();
		ComposingBuilder.Reset();
		ParentPatch.Reset();
		ParentBuilder.Reset();
	}

	// Baseline: whatever MetaSoundPatchB exposed at the point it was added as a node is mirrored
	// on that node. Everything below depends on this starting point being correct.
	TEST_METHOD(ComposedNode_MirrorsParentInputsPresentAtCreation)
	{
		using namespace MetaSoundCompositionMetaverseComplianceTestsPrivate;

		ASSERT_THAT(IsTrue(ComposedNodeHasInput(InputPresentFromCreation)));
	}

	// The gap composition shares with presets: MetaSoundPatchB gains an input after being added
	// as a node (the real-world equivalent being a recook of Plugin2 alone). With MetaSoundA never
	// re-registered, the node does not pick it up.
	TEST_METHOD(ComposedNode_DoesNotPickUpNewParentInputWithoutReregistration)
	{
		using namespace MetaSoundCompositionMetaverseComplianceTestsPrivate;

		AddInputToParent(InputAddedAfterComposed);

		ASSERT_THAT(IsFalse(ComposedNodeHasInput(InputAddedAfterComposed)));
	}

	// The mitigation composition has that a preset's own exposed interface does not:
	// FAutoUpdateRootGraph, triggered here by re-registering MetaSoundA, picks up the change.
	// This is the editor-only, lazily-triggered reconciliation described at the top of this file
	// -- it proves the staleness above is a "MetaSoundA hasn't been touched yet" problem in an
	// editor context, not evidence the real cross-plugin, cooked-build case is safe.
	TEST_METHOD(ComposedNode_PicksUpNewParentInputAfterReregistration)
	{
		using namespace MetaSoundCompositionMetaverseComplianceTestsPrivate;

		AddInputToParent(InputAddedAfterComposed);
		ReregisterParentGraph();
		ReregisterComposingGraph();

		ASSERT_THAT(IsTrue(ComposedNodeHasInput(InputAddedAfterComposed)));
	}

	// The same gap in the other direction: MetaSoundPatchB loses an input it had when it was
	// composed into MetaSoundA. Without MetaSoundA being re-registered, the node keeps exposing an
	// input that no longer exists on its referenced class.
	TEST_METHOD(ComposedNode_DoesNotDropRemovedParentInputWithoutReregistration)
	{
		using namespace MetaSoundCompositionMetaverseComplianceTestsPrivate;

		RemoveInputFromParent(InputPresentFromCreation);

		ASSERT_THAT(IsTrue(ComposedNodeHasInput(InputPresentFromCreation)));
	}

	TEST_METHOD(ComposedNode_DropsRemovedParentInputAfterReregistration)
	{
		using namespace MetaSoundCompositionMetaverseComplianceTestsPrivate;

		RemoveInputFromParent(InputPresentFromCreation);
		ReregisterParentGraph();
		ReregisterComposingGraph();

		ASSERT_THAT(IsFalse(ComposedNodeHasInput(InputPresentFromCreation)));
	}

	// Third category: InputPresentFromCreation's default changes on MetaSoundPatchB, name and
	// type unchanged. Without reregistration, stays frozen on the old default -- expected,
	// matching every other unresynced case in this file.
	TEST_METHOD(ComposedNode_DoesNotPickUpChangedParentDefaultWithoutReregistration)
	{
		using namespace MetaSoundCompositionMetaverseComplianceTestsPrivate;

		ChangeParentInputDefault(InputPresentFromCreation, 2.0f);

		const TOptional<float> Value = GetComposedNodeInputDefault(InputPresentFromCreation);
		ASSERT_THAT(IsTrue(Value.IsSet()));
		ASSERT_THAT(IsTrue(Value.GetValue() == 1.0f));
	}

	// Same edit, with the reregistration already proven sufficient for add/remove.
	//
	// RESULT, and a correction to this test's own first draft: the comment above predicted this
	// would behave like an internal rewire (frozen regardless), reasoning that
	// HasInterfaceUpdate()/DiffAgainstRegistryInterface() sounded scoped to shape, not default
	// literal values. That prediction failed empirically -- reregistration DOES pick up the
	// changed default. Reading FAutoUpdateRootGraph::ProcessMinorVersionUpdate() explains why:
	// once HasInterfaceUpdate() returns true for ANY reason, it runs a full
	// FBaseNodeUpdateTransform::Update() on the node, which re-syncs the whole node (shape AND
	// defaults together), not a partial patch of just whatever specifically changed. So a default
	// literal value evidently does count as part of "interface" for this diff's purposes, despite
	// the name. Composition's default-value handling is therefore closer to the add/remove
	// category than to the internal-rewire one -- reregistration genuinely fixes it.
	TEST_METHOD(ComposedNode_ChangedParentDefaultAfterReregistration)
	{
		using namespace MetaSoundCompositionMetaverseComplianceTestsPrivate;

		ChangeParentInputDefault(InputPresentFromCreation, 2.0f);
		ReregisterParentGraph();
		ReregisterComposingGraph();

		const TOptional<float> Value = GetComposedNodeInputDefault(InputPresentFromCreation);
		ASSERT_THAT(IsTrue(Value.IsSet()));
		ASSERT_THAT(IsTrue(Value.GetValue() == 2.0f));
	}
};

// ---------------------------------------------------------------------------------------------
// Shared by both TEST_CLASS blocks below: the plumbing every generator build needs regardless of
// what it's actually testing, plus the generic "build a generator from a document and read one
// named output" helper. See the file comment above for why this is safe for composition
// specifically (no Input Template node involved) when the preset file's equivalent attempt was
// not.
// ---------------------------------------------------------------------------------------------
namespace MetaSoundCompositionGraphExecutionPrivate
{
	constexpr Metasound::FSampleRate SampleRate = 48000;
	constexpr int32 SamplesPerBlock = 128;
	const FName DummyAudioOutputName(TEXT("UnusedAudio"));

	// A generator is tied to the concept of a playable source; see
	// MetaSoundMetaverseComplianceTests.cpp's BuildGeneratorData() finding for why this is
	// mandatory for any generator build, not just a Source's. Added directly to the composing
	// graph's own interface -- never mirrored from the parent the way a preset's inputs are -- so
	// this hits none of the Input Template issues that blocked the equivalent preset attempt.
	void AddOnPlayInput(FMetaSoundFrontendDocumentBuilder& Builder)
	{
		FMetasoundFrontendClassInput OnPlayInput;
		OnPlayInput.Name = Metasound::Frontend::SourceInterface::Inputs::OnPlay;
		OnPlayInput.TypeName = Metasound::GetMetasoundDataTypeName<Metasound::FTrigger>();
		OnPlayInput.NodeID = FGuid::NewGuid();
		OnPlayInput.VertexID = FGuid::NewGuid();
		OnPlayInput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		OnPlayInput.InitDefault();
		Builder.AddGraphInput(MoveTemp(OnPlayInput));
	}

	// FMetasoundGenerator::OnGenerateAudio's block loop divides by NumChannels *
	// NumFramesPerExecute, which is zero -- and never terminates -- with no declared audio
	// outputs. Every engine precedent that reads a non-audio output carries exactly one
	// throwaway audio output for this reason.
	void AddDummyAudioOutput(FMetaSoundFrontendDocumentBuilder& Builder)
	{
		FMetasoundFrontendClassOutput DummyOutput;
		DummyOutput.Name = DummyAudioOutputName;
		DummyOutput.TypeName = Metasound::GetMetasoundDataTypeName<Metasound::FAudioBuffer>();
		DummyOutput.NodeID = FGuid::NewGuid();
		DummyOutput.VertexID = FGuid::NewGuid();
		DummyOutput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		Builder.AddGraphOutput(MoveTemp(DummyOutput));
	}

	// Builds a fresh, transient generator straight from a document -- no asset, no registration
	// beyond what the caller already did -- executes one block, and reads back a named output.
	// Pattern taken from NodeTestGraphBuilder::BuildGenerator and MetasoundGeneratorTests.cpp's
	// RunSimpleOutputTest (both shipping engine precedents).
	template<typename DataType>
	TOptional<DataType> ReadGraphOutputValue(const FMetasoundFrontendDocument& Document, FName OutputName)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;

		const FTopLevelAssetPath AssetPath(FName(TEXT("/Temp/MetaSoundCompositionGraphExecution")), FName(TEXT("ReadGraph")));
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

		const FOperatorSettings OperatorSettings{SampleRate, static_cast<float>(SampleRate) / SamplesPerBlock};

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

		// ASSERT_THAT() expands to a bare `return;` on failure, which only compiles in a
		// void-returning context. This helper returns TOptional<DataType>, so failures here are
		// plain early-outs; the calling TEST_METHOD's own ASSERT_THAT(IsTrue(Value.IsSet())) is
		// what actually fails the test.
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

// ---------------------------------------------------------------------------------------------
// UE-389282 check #4: does an internal rewire of MetaSoundPatchB's graph (replacing which node
// feeds an existing output, keeping that output's own name/type unchanged) show up on
// MetaSoundA's rendered output, with MetaSoundA never re-registered? This is the composition
// counterpart to the preset file's MetaSoundPresetGraphRewireComplianceTests -- the one that
// settled for a structural check instead of this, for reasons explained in this file's header
// comment. Composition isn't blocked the same way, so this test actually executes the composing
// graph and reads back a real value, which the preset file could not.
// ---------------------------------------------------------------------------------------------

namespace MetaSoundCompositionGraphRewireCompliancePrivate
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

TEST_CLASS_WITH_TAGS(MetaSoundCompositionGraphRewireComplianceTests, "Audio.MetaverseCompliance.MetaSound", "[MustPass]")
{
	TStrongObjectPtr<UMetaSoundPatchBuilder> ParentBuilder;
	TStrongObjectPtr<UObject> ParentPatch;
	TScriptInterface<IMetaSoundDocumentInterface> ParentInterface;

	TStrongObjectPtr<UMetaSoundPatchBuilder> ComposingBuilder;
	TStrongObjectPtr<UObject> ComposingPatch;
	TScriptInterface<IMetaSoundDocumentInterface> ComposingInterface;
	FMetaSoundNodeHandle ComposedNodeHandle;

	FGuid MarkerOutputNodeID;
	FGuid MarkerOutputInputVertexID;

	// Stands in for authoring MetaSoundPatchB in Plugin2 with an internal "Marker" value (fed by
	// a graph Variable set to 1 via an Accessor node), then using it as a node inside MetaSoundA
	// in Plugin1. MetaSoundA exposes the composed node's Marker output as its own graph output,
	// purely as plumbing to let a generator built from A's document read it back -- the thing
	// under test is whether that value reflects B's current internals, not A's own output wiring.
	void CreateParentAndComposingGraph()
	{
		using namespace MetaSoundCompositionGraphRewireCompliancePrivate;
		using namespace MetaSoundCompositionGraphExecutionPrivate;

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

		// Same IsAsset()/path-cache rehoming as MetaSoundCompositionMetaverseComplianceTests --
		// see that class's CreateParentAndComposingGraph() for why both steps are required.
		UPackage* ParentPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundCompositionGraphRewireComplianceTests/%s"), *UniqueSuffix));
		ParentPatch->Rename(nullptr, ParentPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		ParentPatch->ClearFlags(RF_Transient);
		ParentPatch->SetFlags(RF_Standalone);

		if (UMetaSoundPatch* ParentPatchTyped = Cast<UMetaSoundPatch>(ParentPatch.Get()))
		{
			ParentPatchTyped->UnregisterGraphWithFrontend();
			Metasound::Frontend::FMetaSoundAssetRegistrationOptions RegOptions;
			ParentPatchTyped->UpdateAndRegisterForExecution(RegOptions);
		}

		ComposingBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(*FString::Printf(TEXT("MarkerGraphA_Builder_%s"), *UniqueSuffix), Result));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		FMetaSoundFrontendDocumentBuilder& RawComposingBuilder = ComposingBuilder->GetBuilder();
		AddOnPlayInput(RawComposingBuilder);
		AddDummyAudioOutput(RawComposingBuilder);

		ComposedNodeHandle = ComposingBuilder->AddNode(ParentInterface, Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		const FMetasoundFrontendVertex* ComposedMarkerOutput = RawComposingBuilder.FindNodeOutput(ComposedNodeHandle.NodeID, MarkerOutputName);
		ASSERT_THAT(IsNotNull(ComposedMarkerOutput));

		FMetasoundFrontendClassOutput GraphMarkerOutput;
		GraphMarkerOutput.Name = MarkerOutputName;
		GraphMarkerOutput.TypeName = Metasound::GetMetasoundDataTypeName<int32>();
		GraphMarkerOutput.NodeID = FGuid::NewGuid();
		GraphMarkerOutput.VertexID = FGuid::NewGuid();
		GraphMarkerOutput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		const FMetasoundFrontendNode* GraphMarkerOutputNode = RawComposingBuilder.AddGraphOutput(GraphMarkerOutput);
		ASSERT_THAT(IsNotNull(GraphMarkerOutputNode));

		FMetasoundFrontendEdge MarkerEdge;
		MarkerEdge.FromNodeID = ComposedNodeHandle.NodeID;
		MarkerEdge.FromVertexID = ComposedMarkerOutput->VertexID;
		MarkerEdge.ToNodeID = GraphMarkerOutputNode->GetID();
		MarkerEdge.ToVertexID = GraphMarkerOutputNode->Interface.Inputs[0].VertexID;
		RawComposingBuilder.AddEdge(MoveTemp(MarkerEdge));

		ComposingInterface = ComposingBuilder->BuildNewMetaSound(*FString::Printf(TEXT("MarkerGraphA_%s"), *UniqueSuffix));
		ASSERT_THAT(IsNotNull(ComposingInterface.GetObject()));
		ComposingPatch = TStrongObjectPtr<UObject>(ComposingInterface.GetObject());

		UPackage* ComposingPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundCompositionGraphRewireComplianceTests/%s_A"), *UniqueSuffix));
		ComposingPatch->Rename(nullptr, ComposingPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		ComposingPatch->ClearFlags(RF_Transient);
		ComposingPatch->SetFlags(RF_Standalone);

		if (UMetaSoundPatch* ComposingPatchTyped = Cast<UMetaSoundPatch>(ComposingPatch.Get()))
		{
			ComposingPatchTyped->UnregisterGraphWithFrontend();
			Metasound::Frontend::FMetaSoundAssetRegistrationOptions RegOptions;
			ComposingPatchTyped->UpdateAndRegisterForExecution(RegOptions);
		}
	}

	FMetaSoundFrontendDocumentBuilder& GetLiveParentBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(ParentInterface);
	}

	FMetaSoundFrontendDocumentBuilder& GetLiveComposingBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(ComposingInterface);
	}

	// Stands in for MetaSoundPatchB being edited and independently recooked in Plugin2: swap
	// which internal node feeds the Marker output, keeping the output's own name and type
	// unchanged. Same class of edit as "replace the wave player with a sine generator".
	void RewireMarkerSourceInParent()
	{
		using namespace MetaSoundCompositionGraphRewireCompliancePrivate;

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

	// Same mechanism as the sibling structural test's ReregisterComposingGraph(): triggers
	// FAutoUpdateRootGraph by re-registering MetaSoundA.
	void ReregisterComposingGraph()
	{
		using namespace Metasound::Frontend;

		UMetaSoundPatch* ComposingPatchTyped = Cast<UMetaSoundPatch>(ComposingPatch.Get());
		ASSERT_THAT(IsNotNull(ComposingPatchTyped));

		FMetaSoundAssetRegistrationOptions RegOptions;
		ComposingPatchTyped->UpdateAndRegisterForExecution(RegOptions);
	}

	TOptional<int32> ReadComposingMarkerValue()
	{
		using namespace MetaSoundCompositionGraphRewireCompliancePrivate;
		using namespace MetaSoundCompositionGraphExecutionPrivate;

		return ReadGraphOutputValue<int32>(GetLiveComposingBuilder().GetConstDocumentChecked(), MarkerOutputName);
	}

	BEFORE_EACH()
	{
		CreateParentAndComposingGraph();
	}

	AFTER_EACH()
	{
		ComposingPatch.Reset();
		ComposingBuilder.Reset();
		ParentPatch.Reset();
		ParentBuilder.Reset();
	}

	// Baseline: MetaSoundA renders the same Marker value as MetaSoundPatchB at creation time.
	TEST_METHOD(ComposedGraph_RendersParentMarkerValuePresentAtCreation)
	{
		using namespace MetaSoundCompositionGraphRewireCompliancePrivate;

		const TOptional<int32> Value = ReadComposingMarkerValue();
		ASSERT_THAT(IsTrue(Value.IsSet()));
		ASSERT_THAT(IsTrue(Value.GetValue() == MarkerValueA));
	}

	// The open question this class exists to answer: an internal rewire of MetaSoundPatchB that
	// never touches its declared interface, with MetaSoundA never re-registered.
	//
	// RESULT, confirmed empirically (this assertion was first written the other way, expecting
	// the live-factory-lookup theory in this file's header comment to hold -- it does not):
	// MetaSoundA keeps rendering the OLD value. A composed node's actual DSP behavior is baked in
	// at MetaSoundA's own last build/registration, same as its declared interface -- "live lookup
	// by name at operator-build time" (CreateExternalNode(), confirmed real) evidently still
	// resolves against whatever was true when MetaSoundA itself was last compiled, not against
	// MetaSoundPatchB's current live document. Composition gets no more automatic protection
	// against this class of edit than a preset does; it only gets a path to fix it
	// (re-registration) that a preset's own exposed interface lacks.
	TEST_METHOD(ComposedGraph_RenderingAfterInternalRewireWithoutReregistration)
	{
		using namespace MetaSoundCompositionGraphRewireCompliancePrivate;

		RewireMarkerSourceInParent();

		const TOptional<int32> Value = ReadComposingMarkerValue();
		ASSERT_THAT(IsTrue(Value.IsSet()));
		ASSERT_THAT(IsTrue(Value.GetValue() == MarkerValueA));
	}

	// Same edit, but with the re-registration this file's sibling class already proved is
	// sufficient for interface-shape changes.
	TEST_METHOD(ComposedGraph_RenderingAfterInternalRewireWithReregistration)
	{
		using namespace MetaSoundCompositionGraphRewireCompliancePrivate;

		RewireMarkerSourceInParent();
		ReregisterComposingGraph();

		const TOptional<int32> Value = ReadComposingMarkerValue();
		ASSERT_THAT(IsTrue(Value.IsSet()));
		ASSERT_THAT(IsTrue(Value.GetValue() == MarkerValueB));
	}
};

// ---------------------------------------------------------------------------------------------
// UE-389282 check #1: does a composed node's actual resolved SoundWave identity update when
// MetaSoundPatchB's internal wave reference changes, without MetaSoundA being re-registered?
// Same shape of question as the int Marker class above (an internal, non-interface edit), but
// swapping WHICH SoundWave a WaveAsset variable resolves to, instead of swapping an int literal.
// A WaveAsset's own soft identity (FSoundWaveData::GetFName(), not decoded audio) is a cheap,
// exact stand-in for the ticket's literal "does the rendered audio change" check, per the
// workstream's open idea -- this is that idea, implemented against composition specifically,
// where (unlike presets) nothing blocks actually executing the graph.
//
// Both SoundWaves here are transient, content-free, and never decoded -- only IsSoundWaveValid()
// and GetFName() are read, so there is nothing for these to play, and nothing that needs real
// audio data or an on-disk asset.
// ---------------------------------------------------------------------------------------------

namespace MetaSoundCompositionWavePropagationCompliancePrivate
{
	const FName WaveOutputName(TEXT("Wave"));
	const FName WaveSourceAName(TEXT("WaveSourceA"));
	const FName WaveSourceBName(TEXT("WaveSourceB"));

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
	// any proxy/pointer identity (FWaveAsset::operator== is proxy identity, stricter than this:
	// two separate proxies of the same wave compare unequal there, but this would still match).
	FName GetWaveAssetIdentity(const Metasound::FWaveAsset& InWaveAsset)
	{
		if (!InWaveAsset.IsSoundWaveValid())
		{
			return NAME_None;
		}

		const TSharedPtr<const FSoundWaveProxy> Proxy = InWaveAsset.GetWaveProxy();
		return Proxy->GetSoundWaveDataRef()->GetFName();
	}

	// NOT the asset's identity -- a piece of its CONTENT, standing in for "this wave got
	// recooked" (same identity, different data) rather than "this input now points at a
	// different wave" (what the identity tests above already cover). FSoundWaveData::GetDuration()
	// is a plain, non-deprecated getter, cheap to observe without decoding any audio.
	float GetWaveAssetDuration(const Metasound::FWaveAsset& InWaveAsset)
	{
		if (!InWaveAsset.IsSoundWaveValid())
		{
			return -1.0f;
		}

		const TSharedPtr<const FSoundWaveProxy> Proxy = InWaveAsset.GetWaveProxy();
		return Proxy->GetSoundWaveDataRef()->GetDuration();
	}

	// Simulates a recook of Wave: same object identity (same FName, same package), different
	// content. CAVEAT this file's own README for the limits of this simulation -- it exercises
	// USoundWave's own hot-reload publish path (InvalidateCompressedData() -> Publish()), which is
	// only compiled in on PLATFORM_DESKTOP && !UE_BUILD_SHIPPING
	// (UE_USOUNDWAVE_HOT_RELOADING_ENABLED, SoundWave.h:10). A real recook is a fresh package load,
	// not a live in-memory mutation of an already-loaded wave, and shipping builds don't have this
	// publish path at all -- proxies there are frozen per-reader copies by design. This test can
	// only tell us whether MetaSound's OWN document/registry layer adds any EXTRA staleness on top
	// of whatever the wave system itself does in an editor/desktop-dev context; it cannot stand in
	// for an actual cross-plugin cook-and-reload cycle.
	void RecookWaveInPlace(USoundWave& Wave, float NewDuration)
	{
		Wave.Duration = NewDuration;
		Wave.InvalidateCompressedData(false, false);
	}
}

TEST_CLASS_WITH_TAGS(MetaSoundCompositionWavePropagationComplianceTests, "Audio.MetaverseCompliance.MetaSound", "[MustPass]")
{
	TStrongObjectPtr<USoundWave> WaveA;
	TStrongObjectPtr<USoundWave> WaveB;

	TStrongObjectPtr<UMetaSoundPatchBuilder> ParentBuilder;
	TStrongObjectPtr<UObject> ParentPatch;
	TScriptInterface<IMetaSoundDocumentInterface> ParentInterface;

	TStrongObjectPtr<UMetaSoundPatchBuilder> ComposingBuilder;
	TStrongObjectPtr<UObject> ComposingPatch;
	TScriptInterface<IMetaSoundDocumentInterface> ComposingInterface;
	FMetaSoundNodeHandle ComposedNodeHandle;

	FGuid WaveOutputNodeID;
	FGuid WaveOutputInputVertexID;

	// Stands in for authoring MetaSoundPatchB in Plugin2 with an internal WaveAsset value
	// (initially fed by a graph Variable pointing at WaveA via an Accessor node), then using it as
	// a node inside MetaSoundA in Plugin1. Same structure as
	// MetaSoundCompositionGraphRewireComplianceTests above, substituting a WaveAsset Variable for
	// the int32 one.
	void CreateParentAndComposingGraph()
	{
		using namespace MetaSoundCompositionWavePropagationCompliancePrivate;
		using namespace MetaSoundCompositionGraphExecutionPrivate;

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		const FString UniqueSuffix = FGuid::NewGuid().ToString();

		WaveA = TStrongObjectPtr<USoundWave>(MakeTransientSoundWave(*FString::Printf(TEXT("WaveA_%s"), *UniqueSuffix)));
		WaveB = TStrongObjectPtr<USoundWave>(MakeTransientSoundWave(*FString::Printf(TEXT("WaveB_%s"), *UniqueSuffix)));
		WaveA->Duration = 1.0f;
		WaveA->InvalidateCompressedData(false, false);

		ParentBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(*FString::Printf(TEXT("WavePatchB_Builder_%s"), *UniqueSuffix), Result));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		FMetaSoundFrontendDocumentBuilder& RawParentBuilder = ParentBuilder->GetBuilder();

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

		UPackage* ParentPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundCompositionWavePropagationComplianceTests/%s"), *UniqueSuffix));
		ParentPatch->Rename(nullptr, ParentPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		ParentPatch->ClearFlags(RF_Transient);
		ParentPatch->SetFlags(RF_Standalone);

		if (UMetaSoundPatch* ParentPatchTyped = Cast<UMetaSoundPatch>(ParentPatch.Get()))
		{
			ParentPatchTyped->UnregisterGraphWithFrontend();
			Metasound::Frontend::FMetaSoundAssetRegistrationOptions RegOptions;
			ParentPatchTyped->UpdateAndRegisterForExecution(RegOptions);
		}

		ComposingBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(*FString::Printf(TEXT("WaveGraphA_Builder_%s"), *UniqueSuffix), Result));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		FMetaSoundFrontendDocumentBuilder& RawComposingBuilder = ComposingBuilder->GetBuilder();
		AddOnPlayInput(RawComposingBuilder);
		AddDummyAudioOutput(RawComposingBuilder);

		ComposedNodeHandle = ComposingBuilder->AddNode(ParentInterface, Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		const FMetasoundFrontendVertex* ComposedWaveOutput = RawComposingBuilder.FindNodeOutput(ComposedNodeHandle.NodeID, WaveOutputName);
		ASSERT_THAT(IsNotNull(ComposedWaveOutput));

		FMetasoundFrontendClassOutput GraphWaveOutput;
		GraphWaveOutput.Name = WaveOutputName;
		GraphWaveOutput.TypeName = Metasound::GetMetasoundDataTypeName<Metasound::FWaveAsset>();
		GraphWaveOutput.NodeID = FGuid::NewGuid();
		GraphWaveOutput.VertexID = FGuid::NewGuid();
		GraphWaveOutput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		const FMetasoundFrontendNode* GraphWaveOutputNode = RawComposingBuilder.AddGraphOutput(GraphWaveOutput);
		ASSERT_THAT(IsNotNull(GraphWaveOutputNode));

		FMetasoundFrontendEdge WaveEdge;
		WaveEdge.FromNodeID = ComposedNodeHandle.NodeID;
		WaveEdge.FromVertexID = ComposedWaveOutput->VertexID;
		WaveEdge.ToNodeID = GraphWaveOutputNode->GetID();
		WaveEdge.ToVertexID = GraphWaveOutputNode->Interface.Inputs[0].VertexID;
		RawComposingBuilder.AddEdge(MoveTemp(WaveEdge));

		ComposingInterface = ComposingBuilder->BuildNewMetaSound(*FString::Printf(TEXT("WaveGraphA_%s"), *UniqueSuffix));
		ASSERT_THAT(IsNotNull(ComposingInterface.GetObject()));
		ComposingPatch = TStrongObjectPtr<UObject>(ComposingInterface.GetObject());

		UPackage* ComposingPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundCompositionWavePropagationComplianceTests/%s_A"), *UniqueSuffix));
		ComposingPatch->Rename(nullptr, ComposingPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		ComposingPatch->ClearFlags(RF_Transient);
		ComposingPatch->SetFlags(RF_Standalone);

		if (UMetaSoundPatch* ComposingPatchTyped = Cast<UMetaSoundPatch>(ComposingPatch.Get()))
		{
			ComposingPatchTyped->UnregisterGraphWithFrontend();
			Metasound::Frontend::FMetaSoundAssetRegistrationOptions RegOptions;
			ComposingPatchTyped->UpdateAndRegisterForExecution(RegOptions);
		}
	}

	FMetaSoundFrontendDocumentBuilder& GetLiveParentBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(ParentInterface);
	}

	FMetaSoundFrontendDocumentBuilder& GetLiveComposingBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(ComposingInterface);
	}

	// Stands in for MetaSoundPatchB being edited and independently recooked in Plugin2: point the
	// Wave output at a different SoundWave, keeping the output's own name and type unchanged.
	void RewireWaveSourceInParent()
	{
		using namespace MetaSoundCompositionWavePropagationCompliancePrivate;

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

	void ReregisterComposingGraph()
	{
		using namespace Metasound::Frontend;

		UMetaSoundPatch* ComposingPatchTyped = Cast<UMetaSoundPatch>(ComposingPatch.Get());
		ASSERT_THAT(IsNotNull(ComposingPatchTyped));

		FMetaSoundAssetRegistrationOptions RegOptions;
		ComposingPatchTyped->UpdateAndRegisterForExecution(RegOptions);
	}

	FName ReadComposingWaveIdentity()
	{
		using namespace MetaSoundCompositionWavePropagationCompliancePrivate;
		using namespace MetaSoundCompositionGraphExecutionPrivate;

		const TOptional<Metasound::FWaveAsset> Value =
			ReadGraphOutputValue<Metasound::FWaveAsset>(GetLiveComposingBuilder().GetConstDocumentChecked(), WaveOutputName);
		if (!Value.IsSet())
		{
			return NAME_None;
		}
		return GetWaveAssetIdentity(*Value);
	}

	// Same read, but the CONTENT (duration) rather than the identity -- for the recook-in-place
	// check, where identity deliberately never changes.
	float ReadComposingWaveDuration()
	{
		using namespace MetaSoundCompositionWavePropagationCompliancePrivate;
		using namespace MetaSoundCompositionGraphExecutionPrivate;

		const TOptional<Metasound::FWaveAsset> Value =
			ReadGraphOutputValue<Metasound::FWaveAsset>(GetLiveComposingBuilder().GetConstDocumentChecked(), WaveOutputName);
		if (!Value.IsSet())
		{
			return -1.0f;
		}
		return GetWaveAssetDuration(*Value);
	}

	BEFORE_EACH()
	{
		CreateParentAndComposingGraph();
	}

	AFTER_EACH()
	{
		ComposingPatch.Reset();
		ComposingBuilder.Reset();
		ParentPatch.Reset();
		ParentBuilder.Reset();
		WaveB.Reset();
		WaveA.Reset();
	}

	// Baseline: MetaSoundA resolves to the same SoundWave identity as MetaSoundPatchB at creation
	// time.
	TEST_METHOD(ComposedGraph_RendersParentWaveIdentityPresentAtCreation)
	{
		ASSERT_THAT(IsTrue(ReadComposingWaveIdentity() == WaveA->GetFName()));
	}

	// Same finding as MetaSoundCompositionGraphRewireComplianceTests, confirmed empirically there
	// first: MetaSoundA keeps resolving to the OLD wave until it is re-registered. A composed
	// node's actual resolved asset reference is baked in at MetaSoundA's own last
	// build/registration, same as any other internal implementation detail -- this is not
	// specific to int values, it is the general shape of the staleness risk.
	TEST_METHOD(ComposedGraph_WaveIdentityAfterInternalRewireWithoutReregistration)
	{
		RewireWaveSourceInParent();

		ASSERT_THAT(IsTrue(ReadComposingWaveIdentity() == WaveA->GetFName()));
	}

	TEST_METHOD(ComposedGraph_WaveIdentityAfterInternalRewireWithReregistration)
	{
		RewireWaveSourceInParent();
		ReregisterComposingGraph();

		ASSERT_THAT(IsTrue(ReadComposingWaveIdentity() == WaveB->GetFName()));
	}

	// A DIFFERENT question from every test above: not "does A see a changed reference," but "does
	// A see changed CONTENT behind an UNCHANGED reference" -- the actual shape of a real asset
	// recook (same package path, new data), as opposed to a rewire (same graph, pointed at a
	// different asset). Neither MetaSoundPatchB's document nor MetaSoundA's is touched at all
	// here; only WaveA's own content changes, in place. See RecookWaveInPlace()'s comment for why
	// this exercises USoundWave's own hot-reload publish path rather than a real cook-and-reload,
	// and what that does and doesn't prove.
	TEST_METHOD(ComposedGraph_PicksUpRecookedWaveContentWithoutAnyResyncOrReregistration)
	{
		using namespace MetaSoundCompositionWavePropagationCompliancePrivate;

		const float BaselineDuration = ReadComposingWaveDuration();
		ASSERT_THAT(IsTrue(BaselineDuration == 1.0f));

		RecookWaveInPlace(*WaveA, 5.0f);

		const float RecookedDuration = ReadComposingWaveDuration();
		ASSERT_THAT(IsTrue(RecookedDuration == 5.0f));
	}
};

// ---------------------------------------------------------------------------------------------
// Multi-hop composition (MetaSoundA composes MetaSoundB, MetaSoundB composes MetaSoundC): does
// reregistering only the OUTERMOST asset (A) propagate an interface-shape change made TWO levels
// down (on C), or does the intermediate level (B) also need its own independent reregistration?
//
// The theoretical concern going in: FAutoUpdateRootGraph::UpdateExternalDependencies operates on
// one document's own direct External-type nodes when THAT document is reregistered
// (MetasoundFrontendTransform.cpp:628) -- it does not recurse into a composed node's own internal
// document to check its External nodes too. By that reading, reregistering A should only diff A's
// embedded "B" node against B's current declared interface, never touching B's own embedded "C"
// node at all -- leaving two bad possibilities: either B's stale reference to C is silently
// ignored, or the mismatch between B's frozen "C" snapshot and C's current registered class
// causes FGraphBuilder::CreateNode()'s declared-vs-registered interface-size check (confirmed
// unconditional, not editor-gated, MetasoundFrontendGraphBuilder.cpp) to fail outright when A's
// generator is built.
//
// RESULT, confirmed empirically across the full reregistration matrix below (nothing / C only /
// C+B / C+A-not-B / all three): neither bad outcome happens. No scenario ever fails to build --
// the declared-vs-registered mismatch this file worried about never materializes, confirmed only
// once CanBuildAGenerator() reads A's own LIVE, registered document rather than ABuilder's
// pre-materialization snapshot (an earlier version of that check read ABuilder directly, which
// made it invariant across every scenario and proved nothing -- caught in review, see that
// method's own comment). And reregistering ONLY the outermost asset (A) -- never independently
// reregistering the intermediate B -- is still sufficient to propagate C's interface change all
// the way through B's own embedded reference, exactly as it was for one hop. The mechanism is
// FMetasoundAssetBase::RegisterAssetDependencies (MetasoundAssetBase.cpp:747): reregistering any
// asset recursively reregisters every asset it references first, by default
// (FMetaSoundAssetRegistrationOptions::bRegisterDependencies defaults true,
// MetasoundAssetManager.h:76), so reregistering A also reregisters B as a side effect, even though
// this file never calls ReregisterB() in that scenario. See
// MultiHop_BuildAfterDeepInterfaceChangeWithOnlyCAndAReregisteredNotB's own comment for how this
// changes what that test does and doesn't demonstrate.
//
// Checks two things per scenario: whether a generator can be built at all
// (FGraphBuilder::CreateGraph returning non-null), and -- structurally, cheaper and more
// specific -- whether B's own embedded "C" node reflects the new input.
// ---------------------------------------------------------------------------------------------

namespace MetaSoundMultiHopCompositionCompliancePrivate
{
	const FName InputPresentFromCreation(TEXT("PresentFromCreation"));
	const FName InputAddedToC(TEXT("AddedToC"));

	FMetasoundFrontendLiteral MakeFloatLiteral(float InValue)
	{
		FMetasoundFrontendLiteral Literal;
		Literal.Set(InValue);
		return Literal;
	}
}

TEST_CLASS_WITH_TAGS(MetaSoundMultiHopCompositionComplianceTests, "Audio.MetaverseCompliance.MetaSound", "[MustPass]")
{
	TStrongObjectPtr<UMetaSoundPatchBuilder> CBuilder;
	TStrongObjectPtr<UObject> CPatch;
	TScriptInterface<IMetaSoundDocumentInterface> CInterface;

	TStrongObjectPtr<UMetaSoundPatchBuilder> BBuilder;
	TStrongObjectPtr<UObject> BPatch;
	TScriptInterface<IMetaSoundDocumentInterface> BInterface;
	FMetaSoundNodeHandle CNodeHandleInB;

	TStrongObjectPtr<UMetaSoundPatchBuilder> ABuilder;
	TStrongObjectPtr<UObject> APatch;
	TScriptInterface<IMetaSoundDocumentInterface> AInterface;

	// Stands in for a three-plugin chain: MetaSoundC in Plugin3, composed as a node into
	// MetaSoundB in Plugin2, which is itself composed as a node into MetaSoundA in Plugin1.
	void CreateThreeLevelChain()
	{
		using namespace MetaSoundMultiHopCompositionCompliancePrivate;
		using namespace MetaSoundCompositionGraphExecutionPrivate;

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		const FString UniqueSuffix = FGuid::NewGuid().ToString();

		// C: innermost, one float input.
		CBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(*FString::Printf(TEXT("MetaSoundC_Builder_%s"), *UniqueSuffix), Result));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		CBuilder->AddGraphInputNode(InputPresentFromCreation, Metasound::GetMetasoundDataTypeName<float>(), MakeFloatLiteral(1.0f), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		CInterface = CBuilder->BuildNewMetaSound(*FString::Printf(TEXT("MetaSoundC_%s"), *UniqueSuffix));
		ASSERT_THAT(IsNotNull(CInterface.GetObject()));
		CPatch = TStrongObjectPtr<UObject>(CInterface.GetObject());

		// Same IsAsset()/path-cache rehoming as every other class in this file -- C is about to
		// be composed into B, same requirement as the parent in the two-level tests.
		UPackage* CPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundMultiHopCompositionComplianceTests/%s_C"), *UniqueSuffix));
		CPatch->Rename(nullptr, CPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		CPatch->ClearFlags(RF_Transient);
		CPatch->SetFlags(RF_Standalone);
		if (UMetaSoundPatch* CPatchTyped = Cast<UMetaSoundPatch>(CPatch.Get()))
		{
			CPatchTyped->UnregisterGraphWithFrontend();
			Metasound::Frontend::FMetaSoundAssetRegistrationOptions RegOptions;
			CPatchTyped->UpdateAndRegisterForExecution(RegOptions);
		}

		// B: middle, composes C as a node. No interface of its own needed.
		BBuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(*FString::Printf(TEXT("MetaSoundB_Builder_%s"), *UniqueSuffix), Result));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		CNodeHandleInB = BBuilder->AddNode(CInterface, Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		BInterface = BBuilder->BuildNewMetaSound(*FString::Printf(TEXT("MetaSoundB_%s"), *UniqueSuffix));
		ASSERT_THAT(IsNotNull(BInterface.GetObject()));
		BPatch = TStrongObjectPtr<UObject>(BInterface.GetObject());

		// Same treatment -- B is about to be composed into A.
		UPackage* BPackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundMultiHopCompositionComplianceTests/%s_B"), *UniqueSuffix));
		BPatch->Rename(nullptr, BPackage, REN_DontCreateRedirectors | REN_NonTransactional);
		BPatch->ClearFlags(RF_Transient);
		BPatch->SetFlags(RF_Standalone);
		if (UMetaSoundPatch* BPatchTyped = Cast<UMetaSoundPatch>(BPatch.Get()))
		{
			BPatchTyped->UnregisterGraphWithFrontend();
			Metasound::Frontend::FMetaSoundAssetRegistrationOptions RegOptions;
			BPatchTyped->UpdateAndRegisterForExecution(RegOptions);
		}

		// A: outermost, composes B as a node. Needs OnPlay + a dummy audio output directly --
		// never mirrored from anything -- so its own generator can actually be built, same as
		// every other executed test in this file.
		ABuilder = TStrongObjectPtr<UMetaSoundPatchBuilder>(
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(*FString::Printf(TEXT("MetaSoundA_Builder_%s"), *UniqueSuffix), Result));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		FMetaSoundFrontendDocumentBuilder& RawABuilder = ABuilder->GetBuilder();
		AddOnPlayInput(RawABuilder);
		AddDummyAudioOutput(RawABuilder);

		ABuilder->AddNode(BInterface, Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

		AInterface = ABuilder->BuildNewMetaSound(*FString::Printf(TEXT("MetaSoundA_%s"), *UniqueSuffix));
		ASSERT_THAT(IsNotNull(AInterface.GetObject()));
		APatch = TStrongObjectPtr<UObject>(AInterface.GetObject());

		UPackage* APackage = CreatePackage(*FString::Printf(TEXT("/Temp/MetaSoundMultiHopCompositionComplianceTests/%s_A"), *UniqueSuffix));
		APatch->Rename(nullptr, APackage, REN_DontCreateRedirectors | REN_NonTransactional);
		APatch->ClearFlags(RF_Transient);
		APatch->SetFlags(RF_Standalone);
		if (UMetaSoundPatch* APatchTyped = Cast<UMetaSoundPatch>(APatch.Get()))
		{
			APatchTyped->UnregisterGraphWithFrontend();
			Metasound::Frontend::FMetaSoundAssetRegistrationOptions RegOptions;
			APatchTyped->UpdateAndRegisterForExecution(RegOptions);
		}
	}

	FMetaSoundFrontendDocumentBuilder& GetLiveCBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(CInterface);
	}

	FMetaSoundFrontendDocumentBuilder& GetLiveBBuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(BInterface);
	}

	FMetaSoundFrontendDocumentBuilder& GetLiveABuilder()
	{
		return Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(AInterface);
	}

	// Stands in for MetaSoundC being edited and independently recooked in Plugin3: a new input,
	// two composition levels removed from MetaSoundA.
	void AddInputToC()
	{
		using namespace MetaSoundMultiHopCompositionCompliancePrivate;

		FMetasoundFrontendClassInput NewInput;
		NewInput.Name = InputAddedToC;
		NewInput.TypeName = Metasound::GetMetasoundDataTypeName<float>();
		NewInput.NodeID = FGuid::NewGuid();
		NewInput.VertexID = FGuid::NewGuid();
		NewInput.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		NewInput.AddDefault(Metasound::Frontend::DefaultPageID) = MakeFloatLiteral(2.0f);

		const FMetasoundFrontendNode* NewNode = GetLiveCBuilder().AddGraphInput(MoveTemp(NewInput));
		ASSERT_THAT(IsNotNull(NewNode));
	}

	// The step the first draft of this test skipped: without this, C's own REGISTRY entry never
	// changes at all, so there is nothing for B's frozen reference to diverge from in the first
	// place, regardless of what B or A do -- not a real test of the question. Mirrors
	// UnregisterGraphWithFrontend()+UpdateAndRegisterForExecution() used everywhere else in this
	// file for exactly this "make the live edit visible to the registry" purpose.
	void ReregisterC()
	{
		using namespace Metasound::Frontend;
		UMetaSoundPatch* CPatchTyped = Cast<UMetaSoundPatch>(CPatch.Get());
		ASSERT_THAT(IsNotNull(CPatchTyped));
		CPatchTyped->UnregisterGraphWithFrontend();
		FMetaSoundAssetRegistrationOptions RegOptions;
		CPatchTyped->UpdateAndRegisterForExecution(RegOptions);
	}

	void ReregisterB()
	{
		using namespace Metasound::Frontend;
		UMetaSoundPatch* BPatchTyped = Cast<UMetaSoundPatch>(BPatch.Get());
		ASSERT_THAT(IsNotNull(BPatchTyped));
		FMetaSoundAssetRegistrationOptions RegOptions;
		BPatchTyped->UpdateAndRegisterForExecution(RegOptions);
	}

	void ReregisterA()
	{
		using namespace Metasound::Frontend;
		UMetaSoundPatch* APatchTyped = Cast<UMetaSoundPatch>(APatch.Get());
		ASSERT_THAT(IsNotNull(APatchTyped));
		FMetaSoundAssetRegistrationOptions RegOptions;
		APatchTyped->UpdateAndRegisterForExecution(RegOptions);
	}

	// Structural half of the check: does B's OWN embedded "C" node (the frozen Metadata+Interface
	// slice AddGraphNode() captured) reflect the new input? Checked independently of whether A's
	// generator can be built at all, since a silent-staleness result and a build-failure result
	// both need this to tell them apart from "it actually propagated."
	bool BsEmbeddedCNodeHasNewInput()
	{
		using namespace MetaSoundMultiHopCompositionCompliancePrivate;

		const FMetasoundFrontendNode* Node = GetLiveBBuilder().FindNode(CNodeHandleInB.NodeID);
		if (!Node)
		{
			return false;
		}

		return Node->Interface.Inputs.ContainsByPredicate([](const FMetasoundFrontendVertex& Vertex)
		{
			return Vertex.Name == InputAddedToC;
		});
	}

	// The other half: can a generator actually be built from MetaSoundA's current, LIVE document?
	// Caught in review (BugHawk, found by sol, luna): an earlier version of this read ABuilder's
	// own document directly, reasoning that nothing else needs to resolve A through the registry
	// since nothing composes A into anything further. That reasoning doesn't hold -- ABuilder's
	// document diverges from the live, registered one the moment BuildNewMetaSound() materializes
	// it, exactly like ParentBuilder's does elsewhere in this file (see GetLiveParentBuilder()'s
	// own comment), regardless of whether anything else ever looks A up through the registry.
	// Reading ABuilder directly rebuilt the same pre-materialization snapshot on every call, so
	// this check was invariant across every scenario below and never actually exercised whatever
	// ReregisterA() did to the live asset. FindOrBeginBuilding(AInterface) is required here for
	// the same reason it already is for B and C.
	bool CanBuildAGenerator()
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;

		const FTopLevelAssetPath AssetPath(FName(TEXT("/Temp/MetaSoundMultiHopCompositionComplianceTests")), FName(TEXT("BuildCheck")));
		const TUniquePtr<FFrontendGraph> Graph = FGraphBuilder::CreateGraph(GetLiveABuilder().GetConstDocumentChecked(), AssetPath);
		return Graph.IsValid();
	}

	BEFORE_EACH()
	{
		CreateThreeLevelChain();
	}

	AFTER_EACH()
	{
		APatch.Reset();
		ABuilder.Reset();
		BPatch.Reset();
		BBuilder.Reset();
		CPatch.Reset();
		CBuilder.Reset();
	}

	// Baseline: the three-level chain builds fine before any edit.
	TEST_METHOD(MultiHop_BuildsSuccessfullyAtCreation)
	{
		ASSERT_THAT(IsTrue(CanBuildAGenerator()));
	}

	// Without reregistering C at all, C's own REGISTRY entry never changes -- there is nothing
	// for B's frozen reference to diverge from, so this is expected to look identical to the
	// baseline on both axes: no propagation, and the build still succeeds (nothing to mismatch).
	TEST_METHOD(MultiHop_BuildAfterDeepInterfaceChangeWithNothingReregistered)
	{
		AddInputToC();

		ASSERT_THAT(IsFalse(BsEmbeddedCNodeHasNewInput()));
		ASSERT_THAT(IsTrue(CanBuildAGenerator()));
	}

	// Reregistering ONLY C -- its registry entry now has the new input, but nothing has told B
	// to look again, and nothing has told A to look again either.
	TEST_METHOD(MultiHop_BuildAfterDeepInterfaceChangeWithOnlyCReregistered)
	{
		AddInputToC();
		ReregisterC();

		ASSERT_THAT(IsFalse(BsEmbeddedCNodeHasNewInput()));
		ASSERT_THAT(IsTrue(CanBuildAGenerator()));
	}

	// Reregistering C AND the intermediate level (B) -- refreshes B's own embedded reference to
	// C, but never touches A at all.
	TEST_METHOD(MultiHop_BuildAfterDeepInterfaceChangeWithCAndBReregistered)
	{
		AddInputToC();
		ReregisterC();
		ReregisterB();

		ASSERT_THAT(IsTrue(BsEmbeddedCNodeHasNewInput()));
		ASSERT_THAT(IsTrue(CanBuildAGenerator()));
	}

	// THE key test in this class. The question was whether this file's one-hop finding
	// (reregistering just the top level is sufficient for a direct parent/child relationship)
	// generalizes when the actual change is two levels down, past an intermediate B that this
	// test never independently reregisters -- or whether B's own frozen, now-stale reference to C
	// would either silently persist or cause FGraphBuilder::CreateNode()'s declared-vs-registered
	// interface-size check to fail the build outright.
	//
	// RESULT: neither. B's embedded reference to C does pick up the new input, and the build
	// still succeeds. Caught in review (BugHawk, found by sol, luna): an earlier version of this
	// comment framed that as "A's own reregistration alone" propagating the change, as if
	// FAutoUpdateRootGraph itself were somehow reaching two levels deep. That is not what
	// happens, and this test does not isolate A's registration on its own. ReregisterA() calls
	// UMetaSoundPatch::UpdateAndRegisterForExecution() with default options, and
	// FMetaSoundAssetRegistrationOptions::bRegisterDependencies defaults true
	// (MetasoundAssetManager.h:76), so FMetasoundAssetBase::RegisterAssetDependencies
	// (MetasoundAssetBase.cpp:747) runs first and recursively reregisters every asset A
	// references -- which reregisters B too, even though this test never calls ReregisterB()
	// itself. B's own FAutoUpdateRootGraph pass then resyncs its embedded "C" node against C's
	// already-updated registry entry, exactly like MetaSoundCompositionGraphRewireComplianceTests'
	// one-hop case: the same mechanism, one recursion level deeper, not a separate or unexplained
	// one. The finding this test actually demonstrates is narrower than the original comment
	// claimed: reregistering only the outermost asset is enough to fix a staleness two levels
	// down because reregistration cascades to every referenced asset by default, not because of
	// any special-cased deep lookup.
	TEST_METHOD(MultiHop_BuildAfterDeepInterfaceChangeWithOnlyCAndAReregisteredNotB)
	{
		AddInputToC();
		ReregisterC();
		ReregisterA();

		ASSERT_THAT(IsTrue(BsEmbeddedCNodeHasNewInput()));
		ASSERT_THAT(IsTrue(CanBuildAGenerator()));
	}

	// Reregistering all three -- the floor every other scenario is measured against.
	TEST_METHOD(MultiHop_BuildAfterDeepInterfaceChangeWithAllReregistered)
	{
		AddInputToC();
		ReregisterC();
		ReregisterB();
		ReregisterA();

		ASSERT_THAT(IsTrue(BsEmbeddedCNodeHasNewInput()));
		ASSERT_THAT(IsTrue(CanBuildAGenerator()));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
