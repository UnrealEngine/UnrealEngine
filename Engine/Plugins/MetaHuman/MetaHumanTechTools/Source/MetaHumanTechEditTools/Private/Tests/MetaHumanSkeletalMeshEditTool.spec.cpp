// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MetaHumanSkeletalMeshEditTool.h"
#include "SkeletalMeshTool/SkeletalMeshToolInternal.h"
#include "SkeletalMeshEditToolTestUtils.h"

#include "DNAReader.h"
#include "Animation/AnimInstance.h"
#include "Engine/SkeletalMesh.h"
#include "MetaHumanRigEvaluatedState.h"
#include "Misc/FileHelper.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"


BEGIN_DEFINE_SPEC(FMetaHumanSkeletalMeshEditToolSpec,
	"MetaHuman.TechTools.SkeletalMeshEditTool",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

	using FFaceState = FMetaHumanCharacterIdentity::FState;
	using FBodyState = FMetaHumanCharacterBodyIdentity::FState;
	using FRecorder = UE::MetaHuman::SkelMeshToolTest::FDelegateRecorder;
	using EEvent = FRecorder::EEvent;

	// Set by the data-driven wrapper's BeforeEach. Null means the required MetaHuman content (or the
	// pristine mesh build) is unavailable, which that BeforeEach has already reported as an error.
	// Rows early-return on null.
	const UMetaHumanSkeletalMeshEditTool::FIdentityModels* SharedModels = nullptr;
	const UE::MetaHuman::SkelMeshToolTest::FPristineMeshes* PristineMeshes = nullptr;

	// Untouched channels must match byte-for-byte. Edits are driven a full centimeter, so anything
	// under a millimeter is solver noise. Restores re-evaluate the same state and get a small epsilon.
	static constexpr float UntouchedTolerance = 0.0f;
	static constexpr float ChangedTolerance = 1.0e-3f;
	static constexpr float RestoredTolerance = 1.0e-4f;

	/** Creates a shared target set for a working mesh fixture. */
	static TStrongObjectPtr<UMetaHumanSkelMeshTargetSet> MakeTargetSet(const UE::MetaHuman::SkelMeshToolTest::FWorkingMeshFixture& InMeshes)
	{
		TStrongObjectPtr<UMetaHumanSkelMeshTargetSet> TargetSet(NewObject<UMetaHumanSkelMeshTargetSet>(GetTransientPackage()));
		TargetSet->FaceMesh = InMeshes.FaceMesh.Get();
		TargetSet->BodyMesh = InMeshes.BodyMesh.Get();
		TargetSet->FaceDnaMap = InMeshes.FaceDnaMap;
		TargetSet->BodyDnaMap = InMeshes.BodyDnaMap;
		return TargetSet;
	}

	/**
	 * A tool with working mesh targets attached, both live states set, and a clean committed
	 * baseline. Destruction (or Release()) lets GC take everything.
	 */
	struct FToolFixture
	{
		TStrongObjectPtr<UMetaHumanSkeletalMeshEditTool> Tool;
		TStrongObjectPtr<UMetaHumanSkelMeshTargetSet> TargetSet;
		UE::MetaHuman::SkelMeshToolTest::FWorkingMeshFixture Meshes;

		bool IsUsable() const { return Tool.IsValid() && TargetSet.IsValid() && Meshes.HasFace() && Meshes.HasBody(); }

		void ClearTargets()
		{
			TargetSet->FaceMesh = nullptr;
			TargetSet->BodyMesh = nullptr;
			TargetSet->FaceDnaMap.Reset();
			TargetSet->BodyDnaMap.Reset();
		}

		void Release()
		{
			TargetSet.Reset();
			Meshes.Release();
			Tool.Reset();
		}
	};

	/** Builds the fixture. Reports through AddError and returns an unusable fixture on any failure. */
	FToolFixture PrepareToolFixture()
	{
		namespace SkelMeshToolTest = UE::MetaHuman::SkelMeshToolTest;

		FToolFixture Fixture;

		Fixture.Meshes = SkelMeshToolTest::MakeWorkingMeshes(/*bInFace*/ true, /*bInBody*/ true);
		if (!Fixture.Meshes.HasFace() || !Fixture.Meshes.HasBody())
		{
			AddError(TEXT("Failed to build the working mesh fixture"));
			return Fixture;
		}

		const TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
		const TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
		if (!FaceState.IsValid() || !BodyState.IsValid())
		{
			Fixture.Release();
			return Fixture;
		}

		Fixture.Tool = TStrongObjectPtr<UMetaHumanSkeletalMeshEditTool>(NewObject<UMetaHumanSkeletalMeshEditTool>(GetTransientPackage()));

		// This fixture never runs Initialize: the solver-backed rows rely on the class defaults
		// bHasBodyModel / bBodyMeshDrivenByState == true. Assert the reachable premise here so a
		// default flip fails in ONE place instead of as a dozen unrelated ensure failures
		// (bBodyMeshDrivenByState has no public getter; this comment carries that half).
		if (!Fixture.Tool->HasBodyModel())
		{
			AddError(TEXT("PREMISE: a NewObject tool no longer defaults to having a body model; the target-set fixture rows need updating"));
			Fixture.Release();
			return Fixture;
		}

		Fixture.TargetSet = MakeTargetSet(Fixture.Meshes);
		Fixture.Tool->SetTargetSet(Fixture.TargetSet.Get());

		// Apply the face state before the body state: the body apply currently runs face-from-body,
		// which needs a valid face state in place.
		Fixture.Tool->ApplyFaceState(FaceState.ToSharedRef());

		TArray<FTransform> UnusedBones;
		Fixture.Tool->ApplyBodyState(*BodyState, UMetaHumanSkeletalMeshEditTool::EBodyMeshUpdateMode::Full, /*bInEvaluateBodyPose*/ false, UnusedBones);

		// Commit so the baseline is clean: committed == live, dirty flags cleared.
		Fixture.Tool->Commit();

		return Fixture;
	}

	/**
	 * A tool built through the real Initialize path from the archetype edit state. Seed holds the
	 * edit state Initialize consumed; the created meshes are rooted on the fixture.
	 */
	struct FInitializedToolFixture
	{
		TStrongObjectPtr<UMetaHumanSkeletalMeshEditTool> Tool;
		TStrongObjectPtr<UMetaHumanSkelMeshTargetSet> TargetSet;
		TStrongObjectPtr<USkeletalMesh> FaceMesh;
		TStrongObjectPtr<USkeletalMesh> BodyMesh;
		UMetaHumanSkeletalMeshEditTool::FEditState Seed;

		bool IsUsable() const { return Tool.IsValid() && TargetSet.IsValid() && FaceMesh.IsValid() && BodyMesh.IsValid(); }

		void Release()
		{
			TargetSet.Reset();
			FaceMesh.Reset();
			BodyMesh.Reset();
			Tool.Reset();
		}
	};

	/**
	 * Builds the fixture through the real Initialize path, driven by the shared test identity config
	 * (parametric by default; the fixed-body config when the body mesh must be prebuilt rather than
	 * state-driven). Reports through AddError and returns an unusable fixture on any failure.
	 */
	FInitializedToolFixture PrepareInitializedTool(bool bInBodyMeshDrivenByState = true)
	{
		namespace SkelMeshToolTest = UE::MetaHuman::SkelMeshToolTest;

		FInitializedToolFixture Fixture;

		const UMetaHumanSkeletalMeshEditToolConfig* Config = bInBodyMeshDrivenByState
			? SkelMeshToolTest::GetSharedTestIdentityConfig()
			: SkelMeshToolTest::GetSharedFixedBodyTestIdentityConfig();
		if (!Config)
		{
			AddError(TEXT("Failed to build the shared test identity config"));
			return Fixture;
		}

		if (!SkelMeshToolTest::MakeArchetypeEditState(Fixture.Seed))
		{
			AddError(TEXT("Failed to build the archetype edit state"));
			return Fixture;
		}

		Fixture.Tool = TStrongObjectPtr<UMetaHumanSkeletalMeshEditTool>(NewObject<UMetaHumanSkeletalMeshEditTool>(GetTransientPackage()));

		Fixture.TargetSet = TStrongObjectPtr<UMetaHumanSkelMeshTargetSet>(NewObject<UMetaHumanSkelMeshTargetSet>(GetTransientPackage()));
		UMetaHumanSkeletalMeshEditTool::FInitParams InitParams{
			.Config = Config,
			.TargetSet = Fixture.TargetSet.Get(),
		};
		InitParams.InitialState = Fixture.Seed;

		const bool bInitialized = Fixture.Tool->Initialize(InitParams);
		UMetaHumanSkelMeshTargetSet* CreatedMeshes = Fixture.Tool->GetMeshTargets();
		if (!bInitialized || !CreatedMeshes || !CreatedMeshes->FaceMesh || !CreatedMeshes->BodyMesh)
		{
			AddError(TEXT("Initialize failed to create the working meshes"));
			Fixture.Release();
			return Fixture;
		}

		Fixture.FaceMesh = TStrongObjectPtr<USkeletalMesh>(CreatedMeshes->FaceMesh);
		Fixture.BodyMesh = TStrongObjectPtr<USkeletalMesh>(CreatedMeshes->BodyMesh);
		return Fixture;
	}

	// Shared edits.

	/** Drags face gizmo 0 by +1cm in X through the public edit call. Errors and returns false when the
	 *  tool exposes no gizmos. */
	bool DriveFaceGizmoEdit(TNotNull<UMetaHumanSkeletalMeshEditTool*> InTool)
	{
		const TArray<FVector3f> Gizmos = InTool->GetFaceGizmos();
		if (Gizmos.IsEmpty())
		{
			AddError(TEXT("The tool reported no face gizmos"));
			return false;
		}

		InTool->SetFaceGizmoPosition(InTool->GetFaceState(), 0, Gizmos[0] + FVector3f(1.0f, 0.0f, 0.0f), /*bInSymmetric*/ false, /*bInEnforceBounds*/ false);
		return true;
	}

	/** Drives the first body constraint to the top of its range through the public edit call. Errors
	 *  and returns false when the model exposes no constraints. */
	bool DriveBodyConstraintEdit(TNotNull<UMetaHumanSkeletalMeshEditTool*> InTool)
	{
		TArray<FMetaHumanCharacterBodyConstraint> Constraints = InTool->GetBodyConstraints(/*bInScaleWithHeight*/ false);
		if (Constraints.IsEmpty())
		{
			AddError(TEXT("The tool reported no body constraints"));
			return false;
		}

		Constraints[0].bIsActive = true;
		Constraints[0].TargetMeasurement = Constraints[0].MaxMeasurement;
		InTool->SetBodyConstraints(Constraints);
		return true;
	}

	// Delegate-sequence assertion.

	static const TCHAR* DescribeEvent(EEvent InEvent)
	{
		switch (InEvent)
		{
		case EEvent::FaceStateChanged:  return TEXT("FaceStateChanged");
		case EEvent::BodyStateChanged:  return TEXT("BodyStateChanged");
		case EEvent::FaceMeshUpdated:   return TEXT("FaceMeshUpdated");
		case EEvent::BodyMeshUpdated:   return TEXT("BodyMeshUpdated");
		case EEvent::Committed:         return TEXT("Committed");
		default:                        return TEXT("Unknown");
		}
	}

	static FString DescribeEvents(TConstArrayView<EEvent> InEvents)
	{
		FString Result;
		for (EEvent Event : InEvents)
		{
			if (!Result.IsEmpty())
			{
				Result += TEXT(", ");
			}
			Result += DescribeEvent(Event);
		}
		return Result.IsEmpty() ? TEXT("(none)") : Result;
	}

	/** Asserts the recorder saw exactly the expected sequence: order and counts, nothing extra. */
	void TestEventSequence(const FString& InWhat, const FRecorder& InRecorder, std::initializer_list<EEvent> InExpected)
	{
		const TArray<EEvent> Expected(InExpected);
		const TArray<EEvent>& Actual = InRecorder.GetEvents();

		const bool bMatches = (Actual == Expected);
		TestTrue(FString::Printf(TEXT("%s (expected [%s], got [%s])"), *InWhat, *DescribeEvents(Expected), *DescribeEvents(Actual)), bMatches);
	}

END_DEFINE_SPEC(FMetaHumanSkeletalMeshEditToolSpec)

void FMetaHumanSkeletalMeshEditToolSpec::Define()
{
	// Function-scope using directive
	using namespace UE::MetaHuman;

	// Content-independent rows: pure-struct and never-hydrated behavior that must hold always
	Describe("Smoke tests without content", [this]()
	{
		It("Default construction", [this]()
		{
			// State queries are not safe on a never-hydrated tool, so only the delegates, the committed
			// slots and the settings are checked.
			UMetaHumanSkeletalMeshEditTool* Tool = NewObject<UMetaHumanSkeletalMeshEditTool>(GetTransientPackage());
			TestNotNull(TEXT("NewObject creates a tool"), Tool);
			if (!Tool)
			{
				return;
			}

			TestFalse(TEXT("OnFaceStateChanged starts unbound"), Tool->OnFaceStateChanged.IsBound());
			TestFalse(TEXT("OnBodyStateChanged starts unbound"), Tool->OnBodyStateChanged.IsBound());
			TestFalse(TEXT("OnFaceMeshUpdated starts unbound"), Tool->OnFaceMeshUpdated.IsBound());
			TestFalse(TEXT("OnBodyMeshUpdated starts unbound"), Tool->OnBodyMeshUpdated.IsBound());
			TestFalse(TEXT("OnCommitted starts unbound"), Tool->OnCommitted.IsBound());

			const UMetaHumanSkeletalMeshEditTool::FEditState& Committed = Tool->GetCommittedState();
			TestEqual(TEXT("Committed face buffer starts empty"), static_cast<int32>(Committed.FaceStateData.GetSize()), 0);
			TestEqual(TEXT("Committed body buffer starts empty"), static_cast<int32>(Committed.BodyStateData.GetSize()), 0);
			TestFalse(TEXT("No face DNA by default"), Committed.bHasFaceDNA);
			TestFalse(TEXT("No body DNA by default"), Committed.bHasBodyDNA);

			const FMetaHumanSkelMeshToolFaceEvaluationSettings& Settings = Tool->GetFaceEvaluationSettings();
			TestEqual(TEXT("Default global delta"), Settings.GlobalDelta, 1.0f);
			TestEqual(TEXT("Default high frequency delta"), Settings.HighFrequencyDelta, 1.0f);
			TestEqual(TEXT("Default head scale"), Settings.HeadScale, 1.0f);
		});

		It("FEditState::Serialize round-trip", [this]()
		{
			UMetaHumanSkeletalMeshEditTool::FEditState Original;
			Original.bFixedBodyType = true;
			Original.bHasFaceDNA = true;
			Original.bHasBodyDNA = false;
			Original.FaceDNABuffer = { 1, 2, 3, 4, 5 };
			Original.BodyDNABuffer = { 9, 8, 7 };
			const TArray<uint8> FaceStateBytes = { 10, 20, 30, 40 };
			Original.FaceStateData = FSharedBuffer::Clone(FaceStateBytes.GetData(), FaceStateBytes.Num());
			// BodyStateData stays empty to cover the zero-size buffer round-trip.
			Original.FaceEvaluationSettings.GlobalDelta = 0.25f;
			Original.FaceEvaluationSettings.HighFrequencyDelta = 0.5f;
			Original.FaceEvaluationSettings.HeadScale = 2.0f;
			Original.FaceTextureIndex = 7;
			Original.BlendableBodyFallback = EMetaHumanBodyType::f_med_nrw;

			TArray<uint8> Archive;
			FMemoryWriter Writer(Archive);
			Original.Serialize(Writer);
			TestTrue(TEXT("The serializer produced bytes"), Archive.Num() > 0);

			UMetaHumanSkeletalMeshEditTool::FEditState Loaded;
			FMemoryReader Reader(Archive);
			Loaded.Serialize(Reader);

			TestEqual(TEXT("bFixedBodyType"), Loaded.bFixedBodyType, Original.bFixedBodyType);
			TestEqual(TEXT("bHasFaceDNA"), Loaded.bHasFaceDNA, Original.bHasFaceDNA);
			TestEqual(TEXT("bHasBodyDNA"), Loaded.bHasBodyDNA, Original.bHasBodyDNA);
			TestEqual(TEXT("FaceDNABuffer"), Loaded.FaceDNABuffer, Original.FaceDNABuffer);
			TestEqual(TEXT("BodyDNABuffer"), Loaded.BodyDNABuffer, Original.BodyDNABuffer);
			TestTrue(TEXT("FaceStateData round-trips byte-for-byte"),
				SkelMeshToolTest::AreBuffersEqual(Loaded.FaceStateData, Original.FaceStateData));
			TestEqual(TEXT("The empty BodyStateData stays empty"), static_cast<int32>(Loaded.BodyStateData.GetSize()), 0);
			TestEqual(TEXT("GlobalDelta"), Loaded.FaceEvaluationSettings.GlobalDelta, 0.25f);
			TestEqual(TEXT("HighFrequencyDelta"), Loaded.FaceEvaluationSettings.HighFrequencyDelta, 0.5f);
			TestEqual(TEXT("HeadScale"), Loaded.FaceEvaluationSettings.HeadScale, 2.0f);
			TestEqual(TEXT("FaceTextureIndex"), Loaded.FaceTextureIndex, 7);
			TestTrue(TEXT("The set fallback survives"), Loaded.BlendableBodyFallback.IsSet());
			if (Loaded.BlendableBodyFallback.IsSet())
			{
				TestEqual(TEXT("The fallback value survives"),
					static_cast<int32>(Loaded.BlendableBodyFallback.GetValue()), static_cast<int32>(EMetaHumanBodyType::f_med_nrw));
			}

			// The unset-optional case, into a pre-populated destination: loading must clear it.
			UMetaHumanSkeletalMeshEditTool::FEditState NoFallback;
			TArray<uint8> Archive2;
			FMemoryWriter Writer2(Archive2);
			NoFallback.Serialize(Writer2);

			UMetaHumanSkeletalMeshEditTool::FEditState Loaded2;
			Loaded2.BlendableBodyFallback = EMetaHumanBodyType::m_med_nrw;
			FMemoryReader Reader2(Archive2);
			Loaded2.Serialize(Reader2);
			TestFalse(TEXT("An unset fallback loads as unset (overwriting the destination)"), Loaded2.BlendableBodyFallback.IsSet());
		});

		It("Revert and undo uninitialized tool", [this]()
		{
			// A never-initialized tool must not crash on these paths.
			UMetaHumanSkeletalMeshEditTool* Tool = NewObject<UMetaHumanSkeletalMeshEditTool>(GetTransientPackage());
			if (!TestNotNull(TEXT("NewObject creates a tool"), Tool))
			{
				return;
			}

			FRecorder Recorder;
			Recorder.Observe(Tool);

			Tool->RevertToCommitted();
			TestEventSequence(TEXT("RevertToCommitted on an uninitialized tool is silent"), Recorder, {});

			// Contract, pinned (header: OnCommitted "fires after a commit or PostEditUndo"): the
			// broadcast is unconditional, so it fires even though the uninitialized reconcile
			// early-returned.
			Recorder.Reset();
			Tool->PostEditUndo();
			TestEventSequence(TEXT("PostEditUndo fires OnCommitted despite the failed reconcile"), Recorder, { EEvent::Committed });
		});
	});

	Describe("Tool with content", [this]()
	{
		// The MetaHuman content and the pristine mesh fixture are required for these rows, so their absence is reported as an
		// error (a loud failure), not a skip. Every row early-returns on the nulls that have already been reported.
		BeforeEach([this]()
		{
			SharedModels = SkelMeshToolTest::GetSharedIdentityModels();
			PristineMeshes = SkelMeshToolTest::GetSharedPristineMeshes();
			if (!SharedModels)
			{
				AddError(TEXT("MetaHuman identity model data is not available in this workspace. Sync the required MetaHuman content before running this suite."));
			}
			else if (!PristineMeshes)
			{
				AddError(TEXT("The archetype skeletal-mesh fixture could not be built (skeleton assets or DNA interchange unavailable). The mesh-driven rows cannot run."));
			}
		});

		AfterEach([this]()
		{
			SharedModels = nullptr;
			PristineMeshes = nullptr;
		});

		Describe("Smoke tests", [this]()
		{
			It("Initialize", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FInitializedToolFixture Fixture = PrepareInitializedTool();
				if (!Fixture.IsUsable())
				{
					return;
				}

				// Committed state BUFFERS == the seed's, verbatim. (The struct as a whole is not: Initialize
				// overwrites bFixedBodyType, and self-heals BodyMeshName in fixed mode, before seeding.)
				const UMetaHumanSkeletalMeshEditTool::FEditState& Committed = Fixture.Tool->GetCommittedState();
				TestTrue(FString::Printf(TEXT("Committed face buffer equals the seed (%s vs %s)"),
						*SkelMeshToolTest::DescribeBuffer(Committed.FaceStateData), *SkelMeshToolTest::DescribeBuffer(Fixture.Seed.FaceStateData)),
					SkelMeshToolTest::AreBuffersEqual(Committed.FaceStateData, Fixture.Seed.FaceStateData));
				TestTrue(FString::Printf(TEXT("Committed body buffer equals the seed (%s vs %s)"),
						*SkelMeshToolTest::DescribeBuffer(Committed.BodyStateData), *SkelMeshToolTest::DescribeBuffer(Fixture.Seed.BodyStateData)),
					SkelMeshToolTest::AreBuffersEqual(Committed.BodyStateData, Fixture.Seed.BodyStateData));

				// The BODY hydrates as an identity transform, so it serializes back to the seed bytes. The FACE
				// does not: Initialize runs the setup pass after hydration (face-from-body, then any requested
				// variants), which rewrites the live face state -- the live face is the seed REWORKED, and only
				// the committed slot keeps the verbatim seed (asserted above).
				TestTrue(TEXT("The setup pass reworked the live face state away from the seed bytes"),
					SkelMeshToolTest::BuffersDiffer(SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState()), Fixture.Seed.FaceStateData));
				TestTrue(TEXT("Live body state hydrates byte-for-byte from the seed"),
					SkelMeshToolTest::AreBuffersEqual(SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState()), Fixture.Seed.BodyStateData));

				// Dirty flags start clean: a commit straight after Initialize must be a silent no-op.
				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());
				Fixture.Tool->Commit();
				TestEventSequence(TEXT("Commit after Initialize is a no-op"), Recorder, {});

				// Auto-attach: a drag must write the returned face mesh without any target-set update.
				const TArray<FVector3f> BaselineLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0);
				if (BaselineLod0.IsEmpty())
				{
					AddError(TEXT("The created face mesh has no LOD0 vertices"));
					return;
				}

				if (DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					TestTrue(TEXT("The drag wrote the auto-attached face mesh"),
						SkelMeshToolTest::VerticesDiffer(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), ChangedTolerance));
				}
			});

			It("Initialize -> drag -> mesh moved -> Commit", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FInitializedToolFixture Fixture = PrepareInitializedTool();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer SeedFace = Fixture.Tool->GetCommittedState().FaceStateData;
				const TArray<FVector3f> BaselineLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0);

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}

				TestTrue(TEXT("The drag moved the face mesh"),
					SkelMeshToolTest::VerticesDiffer(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), ChangedTolerance));

				Recorder.Reset();
				Fixture.Tool->Commit();

				const FSharedBuffer CommittedFace = Fixture.Tool->GetCommittedState().FaceStateData;
				TestTrue(FString::Printf(TEXT("The commit persisted the edit (%s vs seed %s)"),
						*SkelMeshToolTest::DescribeBuffer(CommittedFace), *SkelMeshToolTest::DescribeBuffer(SeedFace)),
					SkelMeshToolTest::BuffersDiffer(CommittedFace, SeedFace));
				TestTrue(TEXT("The committed face equals the live face"),
					SkelMeshToolTest::AreBuffersEqual(CommittedFace, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestEqual(TEXT("Exactly one OnCommitted"), Recorder.CountOf(EEvent::Committed), 1);
			});

			It("Reset", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				// Releasing is the test here, so this row keeps its explicit release calls.
				TWeakObjectPtr<UMetaHumanSkeletalMeshEditTool> WeakTool = Fixture.Tool.Get();
				Fixture.Tool.Reset();

				CollectGarbage(RF_NoFlags);

				// The tool holds its targets weakly: it collects when unreferenced, and it never keeps the
				// caller's meshes alive.
				TestFalse(TEXT("The unreferenced tool was collected"), WeakTool.IsValid());
				TestTrue(TEXT("The caller-owned face mesh survived the tool"), IsValid(Fixture.Meshes.FaceMesh.Get()));
				TestTrue(TEXT("The caller-owned body mesh survived the tool"), IsValid(Fixture.Meshes.BodyMesh.Get()));
				TestTrue(TEXT("The face mesh still has its LOD data"), !SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.FaceMesh.Get(), 0).IsEmpty());
			});

			It("Post-processing setters accept null meshes and clear the anim blueprint", [this]()
				{
					if (!SharedModels || !PristineMeshes)
					{
						return;
					}

					// Null tolerance: both statics must accept absent meshes.
					UMetaHumanSkeletalMeshEditTool::EnableSkeletalPostProcessing(nullptr, nullptr, FSoftObjectPath(), FSoftObjectPath());
					UMetaHumanSkeletalMeshEditTool::DisableSkeletalPostProcessing(nullptr, nullptr);

					// Disable clears the post-process anim blueprint on real meshes. The positive Enable path
					// needs a content anim blueprint and is not covered.
					UE::MetaHuman::SkelMeshToolTest::FWorkingMeshFixture Meshes = SkelMeshToolTest::MakeWorkingMeshes(/*bInFace*/ true, /*bInBody*/ true);
					if (!Meshes.HasFace() || !Meshes.HasBody())
					{
						AddError(TEXT("Failed to build the working mesh fixture"));
						return;
					}

					UMetaHumanSkeletalMeshEditTool::DisableSkeletalPostProcessing(Meshes.FaceMesh.Get(), Meshes.BodyMesh.Get());
					TestNull(TEXT("The face post-process ABP is cleared"), Meshes.FaceMesh->GetPostProcessAnimBlueprint().Get());
					TestNull(TEXT("The body post-process ABP is cleared"), Meshes.BodyMesh->GetPostProcessAnimBlueprint().Get());
				});
		});

		Describe("Mesh targets", [this]()
		{
			It("No targets: state updates and StateChanged fires, mesh and MeshUpdated do not", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());
				const FSharedBuffer BodyBefore = SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState());
				const TArray<FVector3f> FaceLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.FaceMesh.Get(), 0);
				const TArray<FVector3f> BodyLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.BodyMesh.Get(), 0);

				// Detach (empty targets = detach by contract).
				Fixture.ClearTargets();

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				// Face edit: the state must still update, the mesh must not move, MeshUpdated must not fire.
				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}
				TestTrue(TEXT("The face state still updated while detached"),
					SkelMeshToolTest::BuffersDiffer(FaceBefore, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestEventSequence(TEXT("Detached face edit: StateChanged only"), Recorder, { EEvent::FaceStateChanged });

				// Body edit: same, and the face slot is still rewritten so both state events fire.
				Recorder.Reset();
				if (!DriveBodyConstraintEdit(Fixture.Tool.Get()))
				{
					return;
				}
				TestTrue(TEXT("The body state still updated while detached"),
					SkelMeshToolTest::BuffersDiffer(BodyBefore, SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState())));
				TestEventSequence(TEXT("Detached body edit: the state pair only"), Recorder, { EEvent::BodyStateChanged, EEvent::FaceStateChanged });

				// Neither mesh moved a byte.
				TestTrue(TEXT("The detached face mesh is byte-untouched"),
					SkelMeshToolTest::CompareVertices(FaceLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.FaceMesh.Get(), 0), UntouchedTolerance));
				TestTrue(TEXT("The detached body mesh is byte-untouched"),
					SkelMeshToolTest::CompareVertices(BodyLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.BodyMesh.Get(), 0), UntouchedTolerance));
			});

			It("GCed target does not crash", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				// Drop the face mesh only. The target set holds it strongly, so clear that reference too or
				// nothing is collectable. The DNA map stays attached, leaving the mismatched pair this row covers.
				TWeakObjectPtr<USkeletalMesh> WeakFaceMesh = Fixture.Meshes.FaceMesh.Get();
				Fixture.Meshes.FaceMesh.Reset();
				Fixture.TargetSet->FaceMesh = nullptr;
				CollectGarbage(RF_NoFlags);
				if (WeakFaceMesh.IsValid())
				{
					AddError(TEXT("The face mesh was not collected"));
					return;
				}

				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}

				TestTrue(TEXT("The face state still updated over the stale target"),
					SkelMeshToolTest::BuffersDiffer(FaceBefore, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestEventSequence(TEXT("Stale-target face edit: StateChanged only"), Recorder, { EEvent::FaceStateChanged });
			});

			It("Re-attaching resumes mesh reproduction", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const TArray<FVector3f> FaceLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.FaceMesh.Get(), 0);

				// Detach, edit, re-attach, edit again.
				Fixture.ClearTargets();
				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}
				if (!SkelMeshToolTest::CompareVertices(FaceLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.FaceMesh.Get(), 0), UntouchedTolerance))
				{
					AddError(TEXT("The detached drag unexpectedly wrote the mesh"));
					return;
				}

				Fixture.TargetSet = MakeTargetSet(Fixture.Meshes);
		Fixture.Tool->SetTargetSet(Fixture.TargetSet.Get());

				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}
				TestTrue(TEXT("The re-attached drag wrote the mesh"),
					SkelMeshToolTest::VerticesDiffer(FaceLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.FaceMesh.Get(), 0), ChangedTolerance));
			});

			It("Report failure when no targets", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				Fixture.ClearTargets();

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				TestNull(TEXT("CreateCombinedFaceAndBodyMesh yields null while detached"),
					Fixture.Tool->CreateCombinedFaceAndBodyMesh(TEXT("/Engine/Transient/SkelMeshToolDetachedCombined")));

				// Pre-seed the out arrays so a guard that fails to reset them is caught.
				const FMetaHumanRigEvaluatedState BodyEval = Fixture.Tool->GetBodyState()->GetVerticesAndVertexNormals();
				const FMetaHumanRigEvaluatedState FaceEval = Fixture.Tool->CopyFaceState()->Evaluate();
				TArray<FTransform> OutBones;
				OutBones.Add(FTransform::Identity);
				TestFalse(TEXT("UpdateMeshesFromConformIteration reports failure while detached"),
					Fixture.Tool->UpdateMeshesFromConformIteration(BodyEval, FaceEval, TArray<FVector3f>(), TArray<FRotator3f>(), OutBones));
				TestEqual(TEXT("The conform-iteration out array was reset"), OutBones.Num(), 0);

				OutBones.Add(FTransform::Identity);
				Fixture.Tool->GetDebugBoneTransforms(OutBones);
				TestEqual(TEXT("The debug-bones out array was reset"), OutBones.Num(), 0);

				TestFalse(TEXT("UpdateBodyMeshFromDnaInPlace reports failure while detached"),
					Fixture.Tool->UpdateBodyMeshFromDnaInPlace(SharedModels->BodyArchetypeDna.ToSharedRef()));

				TestNull(TEXT("ImportBodyDna yields null while detached"),
					Fixture.Tool->ImportBodyDna(SharedModels->BodyArchetypeDna.ToSharedRef()));

				TestEventSequence(TEXT("Every detached guard is silent"), Recorder, {});
			});

			It("SetMetaHumanBodyTypeWithPrebuiltMesh duplicates, re-attaches, and skips OnBodyMeshUpdated", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				// The prebuilt is another working duplicate. Same topology only: the tool keeps its old DNA
				// map, so a different-topology prebuilt is a hazard this row does not cover.
				UE::MetaHuman::SkelMeshToolTest::FWorkingMeshFixture Prebuilt = SkelMeshToolTest::MakeWorkingMeshes(/*bInFace*/ false, /*bInBody*/ true);
				if (!Prebuilt.HasBody())
				{
					AddError(TEXT("Failed to build the prebuilt body mesh"));
					return;
				}

				const TArray<FVector3f> OriginalTargetLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.BodyMesh.Get(), 0);

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				// BlendableBody keeps the body parametric so the constraint edit below still works.
				USkeletalMesh* OutBodyMesh = nullptr;
				Fixture.Tool->SetMetaHumanBodyTypeWithPrebuiltMesh(EMetaHumanBodyType::BlendableBody, Prebuilt.BodyMesh.Get(), GetTransientPackage(), OutBodyMesh);

				if (!TestNotNull(TEXT("A duplicate came back"), OutBodyMesh))
				{
					return;
				}
				TStrongObjectPtr<USkeletalMesh> KeepDuplicate(OutBodyMesh);
				TestTrue(TEXT("The duplicate is a new object (not the prebuilt itself)"), OutBodyMesh != Prebuilt.BodyMesh.Get());
				TestTrue(TEXT("The duplicate lives in the requested outer"), OutBodyMesh->GetOuter() == GetTransientPackage());

				// Known issue, pinned: the body target was replaced but no OnBodyMeshUpdated fires.
				TestEventSequence(TEXT("Face update and state pair, no BodyMeshUpdated"), Recorder,
					{ EEvent::FaceMeshUpdated, EEvent::BodyStateChanged, EEvent::FaceStateChanged });

				// A body edit now writes the duplicate. The original target is no longer written.
				const TArray<FVector3f> DuplicateLod0 = SkelMeshToolTest::ReadLodModelVertices(OutBodyMesh, 0);
				if (DriveBodyConstraintEdit(Fixture.Tool.Get()))
				{
					TestTrue(TEXT("The body edit wrote the re-attached duplicate"),
						SkelMeshToolTest::VerticesDiffer(DuplicateLod0, SkelMeshToolTest::ReadLodModelVertices(OutBodyMesh, 0), ChangedTolerance));
					TestTrue(TEXT("The original target is no longer written"),
						SkelMeshToolTest::CompareVertices(OriginalTargetLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.BodyMesh.Get(), 0), UntouchedTolerance));
				}
			});
		});

		Describe("Delegates", [this]()
		{
			It("Face state update fires exactly FaceMeshUpdated then FaceStateChanged", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}

				TestTrue(TEXT("The drag changed the live face state"),
					SkelMeshToolTest::BuffersDiffer(FaceBefore, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestEventSequence(TEXT("Face edit sequence"), Recorder, { EEvent::FaceMeshUpdated, EEvent::FaceStateChanged });
			});

			It("Body state update fires both mesh updates, then both state changes, face last", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer BodyBefore = SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState());

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				if (!DriveBodyConstraintEdit(Fixture.Tool.Get()))
				{
					return;
				}

				TestTrue(TEXT("The constraint edit changed the live body state"),
					SkelMeshToolTest::BuffersDiffer(BodyBefore, SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState())));
				TestEventSequence(TEXT("Body edit sequence"), Recorder,
					{ EEvent::BodyMeshUpdated, EEvent::FaceMeshUpdated, EEvent::BodyStateChanged, EEvent::FaceStateChanged });
			});

			It("Face-only operations broadcast exactly one mesh update and one state change", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				FMetaHumanSkelMeshToolFaceEvaluationSettings Settings;
				Settings.GlobalDelta = 0.5f;
				Fixture.Tool->ApplyFaceEvaluationSettings(Settings);
				TestEventSequence(TEXT("ApplyFaceEvaluationSettings broadcasts"), Recorder, { EEvent::FaceMeshUpdated, EEvent::FaceStateChanged });
				TestEqual(TEXT("The settings were stored"), Fixture.Tool->GetFaceEvaluationSettings().GlobalDelta, 0.5f);

				Recorder.Reset();
				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams Teeth;
				Teeth.ToothLength = 1.0f;
				Fixture.Tool->ApplyEyelashesAndTeethProperties(/*InEyelashesVariantIndex*/ 1, Teeth, /*bInApplyEyelashes*/ true, /*bInApplyTeeth*/ true, ELodUpdateOption::LOD0Only);
				TestEventSequence(TEXT("ApplyEyelashesAndTeethProperties broadcasts"), Recorder, { EEvent::FaceMeshUpdated, EEvent::FaceStateChanged });

				Recorder.Reset();
				Fixture.Tool->ResetFace();
				TestEventSequence(TEXT("ResetFace broadcasts"), Recorder, { EEvent::FaceMeshUpdated, EEvent::FaceStateChanged });

				// The blend preset is a dragged copy of the live state, so the blend has something to move
				// towards.
				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}
				const TSharedRef<FFaceState> Preset = Fixture.Tool->CopyFaceState();
				Fixture.Tool->ResetFace();
				const FSharedBuffer BeforeBlend = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());

				Recorder.Reset();
				const TArray<TSharedPtr<const FFaceState>> Presets = { Preset };
				const float Weights[] = { 1.0f };
				Fixture.Tool->BlendFaceRegion(/*InRegionIndex*/ 0, Fixture.Tool->GetFaceState(), Presets, Weights, EBlendOptions::Both, /*bInBlendSymmetrically*/ false);
				TestTrue(TEXT("The blend changed the live face state"),
					SkelMeshToolTest::BuffersDiffer(BeforeBlend, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestEventSequence(TEXT("BlendFaceRegion broadcasts"), Recorder, { EEvent::FaceMeshUpdated, EEvent::FaceStateChanged });
			});

			It("Parametric body reset reproduces the meshes before broadcasting", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				// Move the body off the baseline first so the reset has something to reset.
				if (!DriveBodyConstraintEdit(Fixture.Tool.Get()))
				{
					return;
				}
				const TArray<FVector3f> MovedBodyLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.BodyMesh.Get(), 0);

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				// The mesh events come before the state pair, which proves the write happened first.
				Fixture.Tool->ResetParametricBody();
				TestEventSequence(TEXT("ResetParametricBody reproduces then broadcasts"), Recorder,
					{ EEvent::BodyMeshUpdated, EEvent::FaceMeshUpdated, EEvent::BodyStateChanged, EEvent::FaceStateChanged });

				TestTrue(TEXT("The reset wrote the body mesh back"),
					SkelMeshToolTest::VerticesDiffer(MovedBodyLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.BodyMesh.Get(), 0), ChangedTolerance));
			});

			It("Rejected state leaves the live state untouched", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				// Two presets, one weight: the blend is rejected and logs an error the framework must expect.
				AddExpectedError(TEXT("Face region blend rejected"), EAutomationExpectedErrorFlags::Contains, 1);

				const TSharedRef<FFaceState> Preset = Fixture.Tool->CopyFaceState();
				const TArray<TSharedPtr<const FFaceState>> Presets = { Preset, Preset };
				const float Weights[] = { 1.0f };
				const TArray<FVector3f> Returned = Fixture.Tool->BlendFaceRegion(0, Fixture.Tool->GetFaceState(), Presets, Weights, EBlendOptions::Both, false);

				TestEventSequence(TEXT("A rejected blend broadcasts nothing"), Recorder, {});
				TestTrue(TEXT("A rejected blend leaves the live face state byte-identical"),
					SkelMeshToolTest::AreBuffersEqual(FaceBefore, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestEqual(TEXT("The rejected blend still returns the current gizmos"), Returned.Num(), Fixture.Tool->GetFaceGizmos().Num());
			});

			It("Queries and state-only variant setters never broadcast and never touch the live states", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());
				const FSharedBuffer BodyBefore = SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState());

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				// The read queries.
				Fixture.Tool->GetFaceGizmos();
				Fixture.Tool->GetFaceLandmarks();
				Fixture.Tool->GetBodyGizmos();
				Fixture.Tool->GetBodyConstraints(/*bInScaleWithHeight*/ true);
				TArray<float> Coefficients;
				Fixture.Tool->GetFaceModelCoefficients(Coefficients);
				Fixture.Tool->GetBodyGlobalDeltaScale();
				Fixture.Tool->SnapshotStates();
				Fixture.Tool->GetCommittedState();
				Fixture.Tool->GetFaceEvaluationSettings();

				// The state-only variant setters write the caller's state, never the tool's.
				const TSharedRef<FFaceState> ScratchState = Fixture.Tool->CopyFaceState();
				const int32 VariantBefore = ScratchState->GetHighFrequencyVariant();
				Fixture.Tool->SetEyelashesVariant(ScratchState, 1);
				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams Teeth;
				Teeth.ToothLength = 1.0f;
				Fixture.Tool->SetTeethVariant(ScratchState, Teeth);
				// BRITTLE ASSUMPTION: the argument is a TEXTURE index but is chosen against a VARIANT value;
				// the TestNotEqual below holds only while the texture->variant mapping keeps index 1 and 2 on
				// distinct variants. If that mapping changes, re-derive the expected variant instead.
				Fixture.Tool->SetHighFrequencyVariantFromTextureIndex(ScratchState, VariantBefore == 1 ? 2 : 1);

				TestEventSequence(TEXT("Queries and state-only setters broadcast nothing"), Recorder, {});
				TestTrue(TEXT("The live face state is byte-identical"),
					SkelMeshToolTest::AreBuffersEqual(FaceBefore, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestTrue(TEXT("The live body state is byte-identical"),
					SkelMeshToolTest::AreBuffersEqual(BodyBefore, SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState())));

				// Read the variant back directly to show the setters wrote the caller's state.
				TestNotEqual(TEXT("The state-only setters wrote the caller's state"),
					ScratchState->GetHighFrequencyVariant(), VariantBefore);
			});

			It("ParametricFitToCompatibilityBody: silent no-op on a blendable body, full sequence otherwise", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				// The archetype body is blendable, so the first call is the no-op path.
				if (Fixture.Tool->GetBodyState()->GetMetaHumanBodyType() != EMetaHumanBodyType::BlendableBody)
				{
					AddError(TEXT("The archetype body is not blendable"));
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				TestFalse(TEXT("A blendable body reports no fit"), Fixture.Tool->ParametricFitToCompatibilityBody());
				TestEventSequence(TEXT("The false path is silent"), Recorder, {});

				// Force a concrete body type. The fit must then run with the full sequence.
				Recorder.Reset();
				Fixture.Tool->SetMetaHumanBodyType(EMetaHumanBodyType::f_med_nrw, UMetaHumanSkeletalMeshEditTool::EBodyMeshUpdateMode::Minimal);
				TestEventSequence(TEXT("SetMetaHumanBodyType fires the coupled sequence"), Recorder,
					{ EEvent::BodyMeshUpdated, EEvent::FaceMeshUpdated, EEvent::BodyStateChanged, EEvent::FaceStateChanged });

				Recorder.Reset();
				TestTrue(TEXT("A concrete body fits back to blendable"), Fixture.Tool->ParametricFitToCompatibilityBody());
				TestEventSequence(TEXT("The fit reproduces then broadcasts"), Recorder,
					{ EEvent::BodyMeshUpdated, EEvent::FaceMeshUpdated, EEvent::BodyStateChanged, EEvent::FaceStateChanged });
				TestEqual(TEXT("The body type is blendable again"),
					static_cast<int32>(Fixture.Tool->GetBodyState()->GetMetaHumanBodyType()), static_cast<int32>(EMetaHumanBodyType::BlendableBody));
			});
		});

		Describe("Apply", [this]()
		{
			It("ApplyFaceState sets a copy and mirrors the state's evaluation settings", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				// Give the caller state distinctive settings through the state core. The tool-level setter
				// would modify the live state.
				const TSharedRef<FFaceState> Caller = Fixture.Tool->CopyFaceState();
				FMetaHumanSkelMeshToolFaceEvaluationSettings CallerSettings;
				CallerSettings.GlobalDelta = 0.5f;
				CallerSettings.HighFrequencyDelta = 0.75f;
				CallerSettings.HeadScale = 1.0f;
				StateOps::ApplyFaceEvaluationSettings(*Caller, CallerSettings);

				const FSharedBuffer CallerBytes = SkelMeshToolTest::SerializeFaceState(*Caller);

				Fixture.Tool->ApplyFaceState(Caller);

				// The stored state is byte-faithful, and the tool mirrored the state's settings.
				TestTrue(TEXT("The live face equals the caller's state"),
					SkelMeshToolTest::AreBuffersEqual(CallerBytes, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestEqual(TEXT("GlobalDelta mirrored from the applied state"), Fixture.Tool->GetFaceEvaluationSettings().GlobalDelta, 0.5f);
				TestEqual(TEXT("HighFrequencyDelta mirrored from the applied state"), Fixture.Tool->GetFaceEvaluationSettings().HighFrequencyDelta, 0.75f);

				// The tool stores a copy: modifying the caller's state afterwards must not leak into live.
				FMetaHumanSkelMeshToolFaceEvaluationSettings Reverted;
				StateOps::ApplyFaceEvaluationSettings(*Caller, Reverted);
				if (!SkelMeshToolTest::BuffersDiffer(CallerBytes, SkelMeshToolTest::SerializeFaceState(*Caller)))
				{
					AddError(TEXT("The caller's state did not change after the apply"));
					return;
				}
				TestTrue(TEXT("The live face still holds the applied bytes (copy, not alias)"),
					SkelMeshToolTest::AreBuffersEqual(CallerBytes, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
			});

			It("ApplyBodyState never modifies the caller's state and honors the debug-bones out contract", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const TSharedPtr<FBodyState> Caller = SkelMeshToolTest::RequireDistinctPreset(*this, *Fixture.Tool->GetBodyState());
				if (!Caller.IsValid())
				{
					return;
				}
				const FSharedBuffer CallerBytes = SkelMeshToolTest::SerializeBodyState(*Caller);
				if (!SkelMeshToolTest::BuffersDiffer(CallerBytes, SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState())))
				{
					AddError(TEXT("The reshaped caller state does not differ from the live body"));
					return;
				}

				// bInEvaluateBodyPose=false: the out array must be emptied, so pre-seed a sentinel.
				TArray<FTransform> DebugBones;
				DebugBones.Add(FTransform::Identity);
				Fixture.Tool->ApplyBodyState(*Caller, UMetaHumanSkeletalMeshEditTool::EBodyMeshUpdateMode::Minimal, /*bInEvaluateBodyPose*/ false, DebugBones);

				TestEqual(TEXT("bInEvaluateBodyPose=false empties the out array"), DebugBones.Num(), 0);
				TestTrue(TEXT("The caller's state is byte-identical after the apply"),
					SkelMeshToolTest::AreBuffersEqual(CallerBytes, SkelMeshToolTest::SerializeBodyState(*Caller)));
				TestTrue(TEXT("The live body took the caller's bytes"),
					SkelMeshToolTest::AreBuffersEqual(CallerBytes, SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState())));

				// bInEvaluateBodyPose=true: the out array is populated from the attached body mesh.
				Fixture.Tool->ApplyBodyState(*Caller, UMetaHumanSkeletalMeshEditTool::EBodyMeshUpdateMode::Minimal, /*bInEvaluateBodyPose*/ true, DebugBones);
				TestTrue(TEXT("bInEvaluateBodyPose=true yields debug bone transforms"), DebugBones.Num() > 0);
				TestTrue(TEXT("The caller's state is still byte-identical (the pose flag went to the copy)"),
					SkelMeshToolTest::AreBuffersEqual(CallerBytes, SkelMeshToolTest::SerializeBodyState(*Caller)));
			});

			It("ApplyBodyStateIfMeshDriven is a total no-op when the body mesh is pre-built", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				// The gate flag only enters through Initialize.
				FInitializedToolFixture Fixture = PrepareInitializedTool(/*bInBodyMeshDrivenByState*/ false);
				if (!Fixture.IsUsable())
				{
					return;
				}

				// A prebuilt (fixed mesh-set) body has NO body solver: the tool's live body state is
				// solver-less and every solver-backed accessor on it check()s. The caller's state is
				// therefore reshaped from the shared PARAMETRIC archetype, and the no-op is observed on
				// the recorder and the body MESH channel -- never by serializing or reshaping the tool's
				// own body state.
				TSharedPtr<FBodyState> ArchetypeState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!ArchetypeState.IsValid())
				{
					return;
				}
				const TSharedPtr<FBodyState> Caller = SkelMeshToolTest::RequireDistinctPreset(*this, *ArchetypeState);
				if (!Caller.IsValid())
				{
					return;
				}

				const TArray<FVector3f> BodyLod0Before = SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0);
				if (BodyLod0Before.IsEmpty())
				{
					AddError(TEXT("The created body mesh has no LOD0 vertices"));
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->ApplyBodyStateIfMeshDriven(*Caller, UMetaHumanSkeletalMeshEditTool::EBodyMeshUpdateMode::Full);

				TestEventSequence(TEXT("The prebuilt-body gate is silent"), Recorder, {});
				TestTrue(TEXT("The prebuilt body mesh is untouched"),
					SkelMeshToolTest::CompareVertices(BodyLod0Before, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), UntouchedTolerance));
			});
		});

		Describe("Commit", [this]()
		{
			It("Committing a clean tool is a silent no-op on every commit function", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer CommittedFace = Fixture.Tool->GetCommittedState().FaceStateData;
				const FSharedBuffer CommittedBody = Fixture.Tool->GetCommittedState().BodyStateData;

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->CommitFaceState();
				Fixture.Tool->CommitBodyState();
				Fixture.Tool->Commit();

				TestEventSequence(TEXT("No OnCommitted on a clean tool"), Recorder, {});
				TestTrue(TEXT("The committed face bytes are untouched"),
					SkelMeshToolTest::AreBuffersEqual(CommittedFace, Fixture.Tool->GetCommittedState().FaceStateData));
				TestTrue(TEXT("The committed body bytes are untouched"),
					SkelMeshToolTest::AreBuffersEqual(CommittedBody, Fixture.Tool->GetCommittedState().BodyStateData));
			});

			It("CommitFaceState persists the face half and the evaluation settings, then goes clean", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer BaselineFace = Fixture.Tool->GetCommittedState().FaceStateData;
				const FSharedBuffer BaselineBody = Fixture.Tool->GetCommittedState().BodyStateData;

				// A settings apply dirties the face and gives the commit a settings side effect to persist.
				FMetaHumanSkelMeshToolFaceEvaluationSettings Settings;
				Settings.GlobalDelta = 0.5f;
				Fixture.Tool->ApplyFaceEvaluationSettings(Settings);

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->CommitFaceState();

				const UMetaHumanSkeletalMeshEditTool::FEditState& Committed = Fixture.Tool->GetCommittedState();
				TestTrue(TEXT("The committed face bytes changed"), SkelMeshToolTest::BuffersDiffer(BaselineFace, Committed.FaceStateData));
				TestTrue(TEXT("The committed face equals the live face"),
					SkelMeshToolTest::AreBuffersEqual(Committed.FaceStateData, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestEqual(TEXT("The evaluation settings were persisted"), Committed.FaceEvaluationSettings.GlobalDelta, 0.5f);
				TestTrue(TEXT("The body half is untouched"), SkelMeshToolTest::AreBuffersEqual(BaselineBody, Committed.BodyStateData));
				TestEventSequence(TEXT("Exactly one OnCommitted"), Recorder, { EEvent::Committed });

				// The dirty flag cleared: a second commit is silent.
				Recorder.Reset();
				Fixture.Tool->CommitFaceState();
				TestEventSequence(TEXT("A second CommitFaceState is a no-op"), Recorder, {});
			});

			It("Face-only edit does not commit through CommitBodyState", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer BaselineFace = Fixture.Tool->GetCommittedState().FaceStateData;
				const FSharedBuffer BaselineBody = Fixture.Tool->GetCommittedState().BodyStateData;

				// Face-only edit: the body flag must stay clean.
				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->CommitBodyState();
				TestEventSequence(TEXT("CommitBodyState on a face-only edit is a no-op"), Recorder, {});
				TestTrue(TEXT("The committed body bytes are untouched"),
					SkelMeshToolTest::AreBuffersEqual(BaselineBody, Fixture.Tool->GetCommittedState().BodyStateData));
				TestTrue(TEXT("The committed face bytes are untouched too (nothing committed)"),
					SkelMeshToolTest::AreBuffersEqual(BaselineFace, Fixture.Tool->GetCommittedState().FaceStateData));

				// A body edit. CommitBodyState persists only the body half even though the edit also
				// rewrote and dirtied the face slot.
				if (!DriveBodyConstraintEdit(Fixture.Tool.Get()))
				{
					return;
				}
				Recorder.Reset();
				Fixture.Tool->CommitBodyState();

				const UMetaHumanSkeletalMeshEditTool::FEditState& Committed = Fixture.Tool->GetCommittedState();
				TestTrue(TEXT("The committed body bytes changed"), SkelMeshToolTest::BuffersDiffer(BaselineBody, Committed.BodyStateData));
				TestTrue(TEXT("The committed body equals the live body"),
					SkelMeshToolTest::AreBuffersEqual(Committed.BodyStateData, SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState())));
				TestTrue(TEXT("The face half is still the baseline"),
					SkelMeshToolTest::AreBuffersEqual(BaselineFace, Committed.FaceStateData));
				TestEventSequence(TEXT("Exactly one OnCommitted"), Recorder, { EEvent::Committed });

				// The face slot is still dirty: CommitFaceState now persists it.
				Recorder.Reset();
				Fixture.Tool->CommitFaceState();
				TestTrue(TEXT("The face half commits afterwards"),
					SkelMeshToolTest::AreBuffersEqual(Fixture.Tool->GetCommittedState().FaceStateData, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestEventSequence(TEXT("Exactly one OnCommitted for the face half"), Recorder, { EEvent::Committed });
			});

			It("Commit triggers a single OnCommitted", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer BaselineFace = Fixture.Tool->GetCommittedState().FaceStateData;
				const FSharedBuffer BaselineBody = Fixture.Tool->GetCommittedState().BodyStateData;

				// One body edit dirties both halves.
				if (!DriveBodyConstraintEdit(Fixture.Tool.Get()))
				{
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->Commit();

				const UMetaHumanSkeletalMeshEditTool::FEditState& Committed = Fixture.Tool->GetCommittedState();
				TestTrue(TEXT("The committed body bytes changed"), SkelMeshToolTest::BuffersDiffer(BaselineBody, Committed.BodyStateData));
				TestTrue(TEXT("The committed face bytes changed"), SkelMeshToolTest::BuffersDiffer(BaselineFace, Committed.FaceStateData));
				TestTrue(TEXT("The committed face equals the live face"), SkelMeshToolTest::AreBuffersEqual(Committed.FaceStateData, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestTrue(TEXT("The committed body equals the live body"), SkelMeshToolTest::AreBuffersEqual(Committed.BodyStateData, SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState())));
				TestEventSequence(TEXT("Exactly one OnCommitted for the combined commit"), Recorder, { EEvent::Committed });

				// Fully clean afterwards.
				Recorder.Reset();
				Fixture.Tool->Commit();
				TestEventSequence(TEXT("A follow-up Commit is a no-op"), Recorder, {});
			});
		});

		Describe("Interactive edit", [this]()
		{
			It("Begin -> drag -> end commits exactly the touched face", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer BaselineFace = Fixture.Tool->GetCommittedState().FaceStateData;
				const FSharedBuffer BaselineBody = Fixture.Tool->GetCommittedState().BodyStateData;

				Fixture.Tool->BeginInteraction();
				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->EndInteraction();

				const UMetaHumanSkeletalMeshEditTool::FEditState& Committed = Fixture.Tool->GetCommittedState();
				TestEventSequence(TEXT("EndInteraction commits once"), Recorder, { EEvent::Committed });
				TestTrue(TEXT("The face half was committed"),
					SkelMeshToolTest::AreBuffersEqual(Committed.FaceStateData, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestTrue(TEXT("The committed face bytes changed"), SkelMeshToolTest::BuffersDiffer(BaselineFace, Committed.FaceStateData));
				TestTrue(TEXT("The untouched body half stayed the baseline"),
					SkelMeshToolTest::AreBuffersEqual(BaselineBody, Committed.BodyStateData));
			});

			It("Begin -> drag -> cancel restores the snapshot without touching the committed slot", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer PreBeginFace = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());
				const FSharedBuffer BaselineCommittedFace = Fixture.Tool->GetCommittedState().FaceStateData;
				const TArray<FVector3f> BaselineFaceLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.FaceMesh.Get(), 0);

				Fixture.Tool->BeginInteraction();
				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}
				if (!SkelMeshToolTest::VerticesDiffer(BaselineFaceLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.FaceMesh.Get(), 0), ChangedTolerance))
				{
					AddError(TEXT("The drag did not move the face mesh"));
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->CancelInteraction();

				TestEventSequence(TEXT("Cancel reproduces both meshes then fires the state pair"), Recorder,
					{ EEvent::BodyMeshUpdated, EEvent::FaceMeshUpdated, EEvent::BodyStateChanged, EEvent::FaceStateChanged });
				TestTrue(TEXT("The live face is byte-identical to the pre-Begin snapshot"),
					SkelMeshToolTest::AreBuffersEqual(PreBeginFace, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));

				// Compute-then-format: the delta is worth reporting on a restored-tolerance judgment, and
				// formatting it as a sibling argument of the comparison would print it before it is written.
				float RestoreDelta = 0.0f;
				const bool bMeshRestored = SkelMeshToolTest::CompareVertices(BaselineFaceLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.Meshes.FaceMesh.Get(), 0), RestoredTolerance, RestoreDelta);
				TestTrue(FString::Printf(TEXT("The face mesh was reproduced back to the baseline (max delta %f)"), RestoreDelta), bMeshRestored);
				TestTrue(TEXT("The committed slot is untouched"),
					SkelMeshToolTest::AreBuffersEqual(BaselineCommittedFace, Fixture.Tool->GetCommittedState().FaceStateData));

				// By design, pinned (see CancelInteraction): the dirty flags stay conservatively set, so
				// the next Commit fires with byte-identical content rather than risk dropping a
				// slipped-through edit.
				Recorder.Reset();
				Fixture.Tool->Commit();
				TestEventSequence(TEXT("A post-Cancel Commit still fires"), Recorder, { EEvent::Committed });
				TestTrue(TEXT("The byte-identical commit did not change the committed bytes"),
					SkelMeshToolTest::AreBuffersEqual(BaselineCommittedFace, Fixture.Tool->GetCommittedState().FaceStateData));
			});

			It("Cancel without Begin is a total no-op", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());
				const FSharedBuffer BodyBefore = SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState());

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->CancelInteraction();

				TestEventSequence(TEXT("Cancel without Begin broadcasts nothing"), Recorder, {});
				TestTrue(TEXT("The live face state is byte-identical"),
					SkelMeshToolTest::AreBuffersEqual(FaceBefore, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestTrue(TEXT("The live body state is byte-identical"),
					SkelMeshToolTest::AreBuffersEqual(BodyBefore, SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState())));
			});
		});

		Describe("Landmarks and gizmo bounds", [this]()
		{
			It("AddFaceLandmark and RemoveFaceLandmark broadcast a state change and return evaluated landmarks", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				int32 FreeVertex = INDEX_NONE;
				for (int32 VertexIndex = 0; VertexIndex < 128; ++VertexIndex)
				{
					if (!Fixture.Tool->HasFaceLandmark(VertexIndex))
					{
						FreeVertex = VertexIndex;
						break;
					}
				}
				if (FreeVertex == INDEX_NONE)
				{
					AddError(TEXT("The first 128 face vertices all carry landmarks; the fixture cannot add one"));
					return;
				}

				const int32 NumBefore = Fixture.Tool->GetFaceLandmarks().Num();

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				const TArray<FVector3f> AfterAdd = Fixture.Tool->AddFaceLandmark(FreeVertex);
				TestEventSequence(TEXT("Add broadcasts a state change only (no mesh update)"), Recorder, { EEvent::FaceStateChanged });
				// Symmetry can add the mirrored counterpart too, so the count grows by one or two.
				TestTrue(FString::Printf(TEXT("Add grew the landmark count (%i -> %i)"), NumBefore, AfterAdd.Num()), AfterAdd.Num() > NumBefore);
				TestTrue(TEXT("HasFaceLandmark reports the added vertex"), Fixture.Tool->HasFaceLandmark(FreeVertex));

				Recorder.Reset();
				Fixture.Tool->Commit();
				TestEventSequence(TEXT("The landmark add marked the face half dirty"), Recorder, { EEvent::Committed });

				Recorder.Reset();
				const TArray<FVector3f> AfterRemove = Fixture.Tool->RemoveFaceLandmark(AfterAdd.Num() - 1);
				TestEventSequence(TEXT("Remove broadcasts a state change only (no mesh update)"), Recorder, { EEvent::FaceStateChanged });
				// Symmetry can remove the mirrored counterpart too, so the count shrinks by one or two.
				TestTrue(FString::Printf(TEXT("Remove shrank the landmark count (%i -> %i)"), AfterAdd.Num(), AfterRemove.Num()), AfterRemove.Num() < AfterAdd.Num());
			});

			It("ResetFaceNeckRegion applies the reset state then refits the neck from the body", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->ResetFaceNeckRegion();

				// ApplyFaceState fires the first mesh-updated/state-changed pair. The face-from-body neck
				// refit fires the second.
				TestEventSequence(TEXT("Reset applies the state then refits the neck"), Recorder,
					{ EEvent::FaceMeshUpdated, EEvent::FaceStateChanged, EEvent::FaceMeshUpdated, EEvent::FaceStateChanged });

				Recorder.Reset();
				Fixture.Tool->Commit();
				TestEventSequence(TEXT("The neck reset marked the face half dirty"), Recorder, { EEvent::Committed });
			});

			It("Gizmo bounds contain the current gizmo values", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				if (Fixture.Tool->GetFaceGizmos().IsEmpty())
				{
					AddError(TEXT("The tool reported no face gizmos"));
					return;
				}

				FVector3f MinPosition, MaxPosition;
				Fixture.Tool->GetFaceGizmoPositionBounds(0, MinPosition, MaxPosition, /*InBBoxReduction*/ 0.2f, /*bInExpandToCurrent*/ true);

				FVector3f Position;
				Fixture.Tool->GetFaceState()->GetGizmoPosition(0, Position);
				TestTrue(TEXT("The current gizmo position sits inside the expanded position bounds"),
					Position.X >= MinPosition.X - UE_KINDA_SMALL_NUMBER && Position.X <= MaxPosition.X + UE_KINDA_SMALL_NUMBER &&
					Position.Y >= MinPosition.Y - UE_KINDA_SMALL_NUMBER && Position.Y <= MaxPosition.Y + UE_KINDA_SMALL_NUMBER &&
					Position.Z >= MinPosition.Z - UE_KINDA_SMALL_NUMBER && Position.Z <= MaxPosition.Z + UE_KINDA_SMALL_NUMBER);

				FVector3f MinRotation, MaxRotation;
				Fixture.Tool->GetFaceGizmoRotationBounds(0, MinRotation, MaxRotation, /*bInExpandToCurrent*/ true);

				FVector3f Rotation;
				Fixture.Tool->GetFaceState()->GetGizmoRotation(0, Rotation);
				TestTrue(TEXT("The current gizmo rotation sits inside the expanded rotation bounds"),
					Rotation.X >= MinRotation.X - UE_KINDA_SMALL_NUMBER && Rotation.X <= MaxRotation.X + UE_KINDA_SMALL_NUMBER &&
					Rotation.Y >= MinRotation.Y - UE_KINDA_SMALL_NUMBER && Rotation.Y <= MaxRotation.Y + UE_KINDA_SMALL_NUMBER &&
					Rotation.Z >= MinRotation.Z - UE_KINDA_SMALL_NUMBER && Rotation.Z <= MaxRotation.Z + UE_KINDA_SMALL_NUMBER);

				float MinScale = 0.0f;
				float MaxScale = 0.0f;
				Fixture.Tool->GetFaceGizmoScaleBounds(0, MinScale, MaxScale, /*bInExpandToCurrent*/ true);

				float Scale = 0.0f;
				Fixture.Tool->GetFaceState()->GetGizmoScale(0, Scale);
				TestTrue(TEXT("The current gizmo scale sits inside the expanded scale bounds"),
					Scale >= MinScale - UE_KINDA_SMALL_NUMBER && Scale <= MaxScale + UE_KINDA_SMALL_NUMBER);
			});

			It("SetTransactionLabel leaves the commit path intact", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				Fixture.Tool->SetTransactionLabel(NSLOCTEXT("MetaHumanSkeletalMeshEditToolSpec", "CustomLabel", "Custom Edit Label"));
				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->Commit();
				TestEventSequence(TEXT("Commit fires with a custom transaction label installed"), Recorder, { EEvent::Committed });

				// An empty label falls back to the default per-commit labels.
				Fixture.Tool->SetTransactionLabel(FText::GetEmpty());
				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}

				Recorder.Reset();
				Fixture.Tool->Commit();
				TestEventSequence(TEXT("Commit fires after clearing the label"), Recorder, { EEvent::Committed });
			});
		});

		Describe("Undo and revert", [this]()
		{
			It("RevertToCommitted discards live divergence and reproduces the meshes", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FInitializedToolFixture Fixture = PrepareInitializedTool();
				if (!Fixture.IsUsable())
				{
					return;
				}

				// A freshly imported mesh and a state reproduce do not agree bit-for-bit, so run one revert
				// first and baseline against the reproduced form.
				Fixture.Tool->RevertToCommitted();
				const TArray<FVector3f> BaselineFaceLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0);

				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}
				if (!SkelMeshToolTest::VerticesDiffer(BaselineFaceLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), ChangedTolerance))
				{
					AddError(TEXT("The drag did not move the face mesh"));
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->RevertToCommitted();

				// The reproduces broadcast MeshUpdated as always (the reproduction helpers are the sole
				// MeshUpdated broadcasters), then the state pair. No OnCommitted -- the header contract
				// excludes RevertToCommitted.
				TestEventSequence(TEXT("Revert reproduces both meshes then fires the state pair"), Recorder,
					{ EEvent::BodyMeshUpdated, EEvent::FaceMeshUpdated, EEvent::BodyStateChanged, EEvent::FaceStateChanged });
				TestTrue(TEXT("The live face re-hydrated to the committed seed"),
					SkelMeshToolTest::AreBuffersEqual(Fixture.Seed.FaceStateData, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));

				// Compute-then-format: the delta is worth reporting on a restored-tolerance judgment, and
				// formatting it as a sibling argument of the comparison would print it before it is written.
				float RestoreDelta = 0.0f;
				const bool bMeshRestored = SkelMeshToolTest::CompareVertices(BaselineFaceLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), RestoredTolerance, RestoreDelta);
				TestTrue(FString::Printf(TEXT("The face mesh was reproduced back to the baseline (max delta %f)"), RestoreDelta), bMeshRestored);

				// The revert also cleared the dirty flags.
				Recorder.Reset();
				Fixture.Tool->Commit();
				TestEventSequence(TEXT("Commit after a revert is a no-op"), Recorder, {});
			});

			It("PostEditUndo reconciles live back to the committed slot and fires OnCommitted last", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FInitializedToolFixture Fixture = PrepareInitializedTool();
				if (!Fixture.IsUsable())
				{
					return;
				}

				// Commit an edit, then diverge live again. The reconcile must land on the committed content.
				// Calling PostEditUndo directly avoids depending on the editor transaction buffer.
				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}
				Fixture.Tool->Commit();
				const FSharedBuffer CommittedFace = Fixture.Tool->GetCommittedState().FaceStateData;

				if (!DriveFaceGizmoEdit(Fixture.Tool.Get()))
				{
					return;
				}
				if (!SkelMeshToolTest::BuffersDiffer(CommittedFace, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())))
				{
					AddError(TEXT("Live did not diverge from the committed slot"));
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				Fixture.Tool->PostEditUndo();

				TestEventSequence(TEXT("PostEditUndo reconciles then fires OnCommitted last"), Recorder,
					{ EEvent::BodyMeshUpdated, EEvent::FaceMeshUpdated, EEvent::BodyStateChanged, EEvent::FaceStateChanged, EEvent::Committed });
				TestTrue(TEXT("The live face equals the committed content"),
					SkelMeshToolTest::AreBuffersEqual(CommittedFace, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));

				// The reconcile cleared the dirty flags.
				Recorder.Reset();
				Fixture.Tool->Commit();
				TestEventSequence(TEXT("Commit after the reconcile is a no-op"), Recorder, {});
			});
		});

		Describe("Import fit and conform", [this]()
		{
			It("ImportFromTargetVertices: guard code without a head entry, sets the fitted state on success", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				// No head entry: the guard rejects and logs an error the framework must expect.
				AddExpectedError(TEXT("must contain a head mesh entry"), EAutomationExpectedErrorFlags::Contains, 1);
				TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> NoHead;
				NoHead.Add(EHeadFitToTargetMeshes::LeftEye).SetNumZeroed(4);
				FFitToTargetOptions Options;
				Options.AlignmentOptions = EAlignmentOptions::None;
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Missing head entry"),
					Fixture.Tool->ImportFromTargetVertices(*SharedModels, NoHead, Options), UMetaHumanSkeletalMeshEditTool::EImportErrorCode::NoHeadMeshPresent);
				TestEventSequence(TEXT("The guard path is silent"), Recorder, {});
				TestTrue(TEXT("The live face is untouched"),
					SkelMeshToolTest::AreBuffersEqual(FaceBefore, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));

				// Success: fit to the live state's own part vertices. The fitted state must be set through
				// ApplyFaceState, so the face broadcast pair fires.
				const TSharedRef<FFaceState> LiveCopy = Fixture.Tool->CopyFaceState();
				const TArray<FVector3f> EvaluatedVertices = LiveCopy->Evaluate().Vertices;
				TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> TargetVertices;
				for (const TPair<EHeadFitToTargetMeshes, int32>& Part : SkelMeshToolTest::GetHeadPartDnaMeshIndices())
				{
					const int32 VertexCount = StateOps::GetNumFaceLOD0MeshVertices(*SharedModels, Part.Key);
					if (VertexCount <= 0)
					{
						AddError(FString::Printf(TEXT("Face model reported no vertices for part %i"), (int32)Part.Key));
						return;
					}
					TargetVertices.Add(Part.Key, SkelMeshToolTest::HarvestFacePartVertices(*LiveCopy, EvaluatedVertices, Part.Value, VertexCount));
				}

				Recorder.Reset();
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Self-fit import"),
					Fixture.Tool->ImportFromTargetVertices(*SharedModels, TargetVertices, Options), UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success);
				TestEventSequence(TEXT("The fitted state set through ApplyFaceState"), Recorder, { EEvent::FaceMeshUpdated, EEvent::FaceStateChanged });
			});

			It("ImportFromTemplateMeshes rejects an invalid template before touching anything", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				// A garbage-flagged object is the representable invalid template. Any concrete class works
				// as the stand-in. The bare UObject class is abstract and cannot be constructed.
				AddExpectedError(TEXT("invalid template mesh"), EAutomationExpectedErrorFlags::Contains, 1);
				UObject* GarbageTemplate = NewObject<UMetaHumanSkeletalMeshEditTool>(GetTransientPackage());
				GarbageTemplate->MarkAsGarbage();

				UMetaHumanSkeletalMeshEditTool::FConformTemplateMeshes Templates{ GarbageTemplate };
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Garbage template"),
					Fixture.Tool->ImportFromTemplateMeshes(*SharedModels, Templates, UMetaHumanSkeletalMeshEditTool::FImportFromTemplateParams()),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::InvalidHeadMesh);

				TestEventSequence(TEXT("The guard path is silent"), Recorder, {});
				TestTrue(TEXT("The live face is untouched"),
					SkelMeshToolTest::AreBuffersEqual(FaceBefore, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
			});

			It("OutBodyStateToCommit: set on success, untouched on failure", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				// Build a real conform target from the body archetype DNA.
				TArray<FVector3f> TargetVertices;
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Conform target extraction"),
					UMetaHumanSkeletalMeshEditTool::GetMeshForBodyConforming(*SharedModels, SharedModels->BodyArchetypeDna.ToSharedRef(), nullptr, TargetVertices),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success);
				TArray<FVector3f> JointTranslations;
				TArray<FVector3f> JointRotations;
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Conform joints extraction"),
					UMetaHumanSkeletalMeshEditTool::GetJointsForBodyConforming(*SharedModels, SharedModels->BodyArchetypeDna.ToSharedRef(), JointTranslations, JointRotations),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success);
				if (TargetVertices.IsEmpty() || JointRotations.IsEmpty())
				{
					AddError(TEXT("The conforming extraction returned no data"));
					return;
				}

				// Failure must leave the out-param untouched: pre-seed a sentinel and check pointer identity.
				AddExpectedError(TEXT("no target vertices supplied"), EAutomationExpectedErrorFlags::Contains, 1);
				TSharedPtr<FBodyState> OutState = MakeShared<FBodyState>(*Fixture.Tool->GetBodyState());
				const FBodyState* Sentinel = OutState.Get();
				TestFalse(TEXT("An empty conform target is rejected"),
					Fixture.Tool->ConformBody(TArray<FVector3f>(), TArray<FVector3f>(), /*bInRepose*/ true, /*bInEstimateJointsFromMesh*/ false, OutState));
				TestTrue(TEXT("The failed conform left the out-param untouched"), OutState.Get() == Sentinel);

				// Success replaces the out-param with the applied state, byte-equal to live.
				TestTrue(TEXT("The conform succeeds"),
					Fixture.Tool->ConformBody(TargetVertices, JointRotations, /*bInRepose*/ true, /*bInEstimateJointsFromMesh*/ false, OutState));
				TestTrue(TEXT("The out-param was replaced"), OutState.Get() != Sentinel);
				if (OutState.IsValid())
				{
					TestTrue(TEXT("The out state matches the applied live body byte-for-byte"),
						SkelMeshToolTest::AreBuffersEqual(SkelMeshToolTest::SerializeBodyState(*OutState), SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState())));
				}

				// A failed SetBodyJoints must preserve the previous out-param value.
				AddExpectedError(TEXT("Cannot set body joints"), EAutomationExpectedErrorFlags::Contains, 1);
				const FBodyState* ConformResult = OutState.Get();
				TestFalse(TEXT("Empty joint arrays are rejected"),
					Fixture.Tool->SetBodyJoints(TArray<FVector3f>(), TArray<FVector3f>(), /*bInImportHelperJoints*/ true, OutState));
				TestTrue(TEXT("The failed joints call preserved the conform result"), OutState.Get() == ConformResult);
			});

			It("ParametricFitToDnaBody: silent guard without body DNA, one folded apply on success", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				// No body DNA in the edit state: false, silent, out-param untouched.
				TSharedPtr<FBodyState> OutState = MakeShared<FBodyState>(*Fixture.Tool->GetBodyState());
				const FBodyState* Sentinel = OutState.Get();
				TestFalse(TEXT("No body DNA reports false"),
					Fixture.Tool->ParametricFitToDnaBody(UMetaHumanSkeletalMeshEditTool::FEditState(), *SharedModels, OutState));
				TestEventSequence(TEXT("The guard path is silent"), Recorder, {});
				TestTrue(TEXT("The out-param is untouched"), OutState.Get() == Sentinel);

				// Success: the archetype body DNA as the edit-state buffer. The fit runs exactly one full
				// apply and folds the blendable body type into the result before applying.
				UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams DnaPaths;
				if (!SkelMeshToolTest::ResolveIdentityModelInitParams(DnaPaths))
				{
					AddError(TEXT("Failed to resolve the DNA paths"));
					return;
				}
				UMetaHumanSkeletalMeshEditTool::FEditState WithBodyDna;
				WithBodyDna.bHasBodyDNA = true;
				if (!FFileHelper::LoadFileToArray(WithBodyDna.BodyDNABuffer, *DnaPaths.BodyArchetypeDnaPath))
				{
					AddError(TEXT("Failed to load the body archetype DNA bytes"));
					return;
				}

				Recorder.Reset();
				TestTrue(TEXT("The parametric fit succeeds"), Fixture.Tool->ParametricFitToDnaBody(WithBodyDna, *SharedModels, OutState));
				TestEventSequence(TEXT("Exactly one full apply"), Recorder,
					{ EEvent::BodyMeshUpdated, EEvent::FaceMeshUpdated, EEvent::BodyStateChanged, EEvent::FaceStateChanged });
				TestTrue(TEXT("The out-param was replaced"), OutState.Get() != Sentinel);
				if (OutState.IsValid())
				{
					TestEqual(TEXT("The blendable body type was folded into the out state"),
						static_cast<int32>(OutState->GetMetaHumanBodyType()), static_cast<int32>(EMetaHumanBodyType::BlendableBody));
					TestTrue(TEXT("The out state matches the applied live body byte-for-byte"),
						SkelMeshToolTest::AreBuffersEqual(SkelMeshToolTest::SerializeBodyState(*OutState), SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState())));
				}
			});

			It("SetToTargetPosedState: an empty buffer is rejected silently; a valid one runs both applies", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());
				const FSharedBuffer BodyBefore = SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState());

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				// A corrupt buffer is accepted by the decoder, so the empty buffer is the only deterministic
				// reject.
				TestFalse(TEXT("An empty posed buffer is rejected"), Fixture.Tool->SetToTargetPosedState(FSharedBuffer()));
				TestEventSequence(TEXT("The rejected buffer is silent"), Recorder, {});
				TestTrue(TEXT("The live face is untouched"),
					SkelMeshToolTest::AreBuffersEqual(FaceBefore, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
				TestTrue(TEXT("The live body is untouched"),
					SkelMeshToolTest::AreBuffersEqual(BodyBefore, SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState())));

				// The posed buffer drives a face refit, then the body applies unposed. The event sequence
				// shows both applies ran, in order.
				const FSharedBuffer PosedBuffer = SkelMeshToolTest::SerializeBodyState(*Fixture.Tool->GetBodyState());
				Recorder.Reset();
				TestTrue(TEXT("A valid posed buffer succeeds"), Fixture.Tool->SetToTargetPosedState(PosedBuffer));
				TestEventSequence(TEXT("Face refit then Minimal body apply"), Recorder,
					{ EEvent::FaceMeshUpdated, EEvent::FaceStateChanged,
					  EEvent::BodyMeshUpdated, EEvent::FaceMeshUpdated, EEvent::BodyStateChanged, EEvent::FaceStateChanged });
			});
		});

		Describe("DNA", [this]()
		{
			It("ApplyFaceDna fires one mesh update and never a state change", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				const FSharedBuffer FaceStateBefore = SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState());

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				// bInResettingToArchetypeDNA=true: the input is the archetype DNA, so the DNA-vs-state
				// comparison is skipped.
				bool bUpdatedFaceMesh = false;
				USkeletalMesh* InOutFaceMesh = nullptr;
				const TSharedPtr<IDNAReader> Applied = Fixture.Tool->ApplyFaceDna(
					UMetaHumanSkeletalMeshEditTool::FEditState(), *SharedModels, SharedModels->FaceArchetypeDna.ToSharedRef(),
					ELodUpdateOption::LOD0Only, /*bInResettingToArchetypeDNA*/ true, bUpdatedFaceMesh, InOutFaceMesh);

				TestTrue(TEXT("A DNA reader came back"), Applied.IsValid());
				TestTrue(TEXT("The face mesh was updated"), bUpdatedFaceMesh);
				TestNotNull(TEXT("The in-out mesh was set"), InOutFaceMesh);

				// Applying DNA is not a state change.
				TestEventSequence(TEXT("One FaceMeshUpdated, nothing else"), Recorder, { EEvent::FaceMeshUpdated });
				TestTrue(TEXT("The live face state is byte-identical"),
					SkelMeshToolTest::AreBuffersEqual(FaceStateBefore, SkelMeshToolTest::SerializeFaceState(*Fixture.Tool->GetFaceState())));
			});

			It("ApplyFaceDna while detached returns null and stays silent", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FToolFixture Fixture = PrepareToolFixture();
				if (!Fixture.IsUsable())
				{
					return;
				}

				Fixture.ClearTargets();

				FRecorder Recorder;
				Recorder.Observe(Fixture.Tool.Get());

				bool bUpdatedFaceMesh = true;   // pre-set so an untouched out-param cannot pass
				USkeletalMesh* InOutFaceMesh = nullptr;
				const TSharedPtr<IDNAReader> Applied = Fixture.Tool->ApplyFaceDna(
					UMetaHumanSkeletalMeshEditTool::FEditState(), *SharedModels, SharedModels->FaceArchetypeDna.ToSharedRef(),
					ELodUpdateOption::LOD0Only, /*bInResettingToArchetypeDNA*/ true, bUpdatedFaceMesh, InOutFaceMesh);

				TestFalse(TEXT("No DNA comes back while detached"), Applied.IsValid());
				TestFalse(TEXT("The out flag reports no mesh update"), bUpdatedFaceMesh);
				TestEventSequence(TEXT("The detached path is silent"), Recorder, {});
			});

			It("ImportBodyDna creates a new transient mesh and does not re-attach it", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				// ImportBodyDna builds against the body skeleton, which only Initialize seeds.
				FInitializedToolFixture Fixture = PrepareInitializedTool();
				if (!Fixture.IsUsable())
				{
					return;
				}

				// Compatible DNA: a fresh transient mesh, distinct from the attached target.
				USkeletalMesh* Imported = Fixture.Tool->ImportBodyDna(SharedModels->BodyArchetypeDna.ToSharedRef());
				if (!TestNotNull(TEXT("Compatible body DNA imports a mesh"), Imported))
				{
					return;
				}
				TStrongObjectPtr<USkeletalMesh> KeepImported(Imported);
				TestTrue(TEXT("The imported mesh is a new object"), Imported != Fixture.BodyMesh.Get());

				// Not re-attached: a body edit still writes the original target and leaves the imported mesh
				// untouched.
				const TArray<FVector3f> ImportedLod0 = SkelMeshToolTest::ReadLodModelVertices(Imported, 0);
				const TArray<FVector3f> AttachedLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0);
				if (DriveBodyConstraintEdit(Fixture.Tool.Get()))
				{
					TestTrue(TEXT("The body edit wrote the original attached target"),
						SkelMeshToolTest::VerticesDiffer(AttachedLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), ChangedTolerance));
					TestTrue(TEXT("The imported mesh is byte-untouched"),
						SkelMeshToolTest::CompareVertices(ImportedLod0, SkelMeshToolTest::ReadLodModelVertices(Imported, 0), UntouchedTolerance));
				}

				// Incompatible face DNA is rejected. Occurrences=0 (at-least-once, count unpinned): the
				// compatibility guard logs from MetaHumanSkeletalMeshUtils, a lower layer, and pinning its
				// exact log cadence would couple this row to that layer's internals.
				AddExpectedMessage(TEXT("Joint count mismatch"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
				TestNull(TEXT("Incompatible face DNA is rejected"), Fixture.Tool->ImportBodyDna(SharedModels->FaceArchetypeDna.ToSharedRef()));
			});
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
