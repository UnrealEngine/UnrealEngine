// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MetaHumanSkeletalMeshEditTool.h"
#include "SkeletalMeshTool/SkeletalMeshToolInternal.h"
#include "SkeletalMeshEditToolTestUtils.h"

#include "MetaHumanMeshMerge.h"
#include "MetaHumanRigEvaluatedState.h"

#include "DNAReader.h"
#include "DNAAsset.h"
#include "DNAAssetUserData.h"
#include "DNAUtils.h"
#include "SkelMeshDNAUtils.h"

#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "MeshDescription.h"
#include "SkeletalMeshAttributes.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/ConstraintInstance.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"


BEGIN_DEFINE_SPEC(FMetaHumanSkeletalMeshEditToolMeshOpsSpec,
	"MetaHuman.TechTools.SkeletalMeshEditToolMeshOps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

	using FFaceState = FMetaHumanCharacterIdentity::FState;
	using FBodyState = FMetaHumanCharacterBodyIdentity::FState;
	using FFixture = UE::MetaHuman::SkelMeshToolTest::FWorkingMeshFixture;

	// Set by the data-driven wrapper's BeforeEach. Null means the required MetaHuman content (or the
	// pristine mesh build) is unavailable, which that BeforeEach has already reported as an error.
	// Rows early-return on null.
	const UMetaHumanSkeletalMeshEditTool::FIdentityModels* SharedModels = nullptr;
	const UE::MetaHuman::SkelMeshToolTest::FPristineMeshes* PristineMeshes = nullptr;

	// Comparison tolerances. 
	// "Untouched" means the op must not have written the channel at all, so the bytes are literally the same and zero tolerance is correct. 
	// "Restored" and "reproduced" go through a deterministic re-evaluation and get a small epsilon.
	static constexpr float UntouchedTolerance = 0.0f;
	static constexpr float RestoredTolerance = 1.0e-4f;
	static constexpr float RefPoseTolerance = 1.0e-6f;
	// Premise edits are driven a full centimeter, so anything under a millimeter is solver noise.
	static constexpr float ChangedTolerance = 1.0e-3f;

	// The asset merge pairs body:face LODs {0:1, 1:3, 2:5, 3:7}, so it needs face LODs up to 7 and body
	// LODs up to 3. The transient LOD0Only pairing needs only body LOD0 + face LOD1.
	static constexpr int32 MergeRequiredFaceLods = 8;
	static constexpr int32 MergeRequiredBodyLods = 4;

	/**
	 * Working face mesh normalized to the archetype state (see the normalization note in the header).
	 * On success OutBaselineLod0 holds the LOD0 vertices after reproducing OutState into the mesh.
	 * Reports through AddError and returns false when any piece cannot be built.
	 */
	bool PrepareFaceFixture(FFixture& OutFixture, TSharedPtr<FFaceState>& OutState, TArray<FVector3f>& OutBaselineLod0)
	{
		namespace SkelMeshToolTest = UE::MetaHuman::SkelMeshToolTest;

		OutFixture = SkelMeshToolTest::MakeWorkingMeshes(/*bInFace*/ true, /*bInBody*/ false);
		if (!OutFixture.HasFace())
		{
			AddError(TEXT("Failed to duplicate the pristine face mesh into a working fixture"));
			return false;
		}

		OutState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
		if (!OutState.IsValid())
		{
			return false;
		}

		UE::MetaHuman::MeshOps::ReproduceFaceMesh(
			OutFixture.FaceMesh.Get(), OutFixture.FaceDnaMap, *OutState, OutState->Evaluate(), ELodUpdateOption::All, nullptr, nullptr);

		OutBaselineLod0 = SkelMeshToolTest::ReadLodModelVertices(OutFixture.FaceMesh.Get(), 0);
		if (OutBaselineLod0.IsEmpty())
		{
			AddError(TEXT("The normalized face mesh reported no LOD0 vertices"));
			return false;
		}
		return true;
	}

	/**
	 * Working body mesh normalized to the archetype state. The baseline pass uses
	 * bInUpdateDnaState=false so the mesh's DNA user data stays the pristine archetype. Several rows
	 * assert against exactly that.
	 */
	bool PrepareBodyFixture(FFixture& OutFixture, TSharedPtr<FBodyState>& OutState, TArray<FVector3f>& OutBaselineLod0)
	{
		namespace SkelMeshToolTest = UE::MetaHuman::SkelMeshToolTest;

		OutFixture = SkelMeshToolTest::MakeWorkingMeshes(/*bInFace*/ false, /*bInBody*/ true);
		if (!OutFixture.HasBody())
		{
			AddError(TEXT("Failed to duplicate the pristine body mesh into a working fixture"));
			return false;
		}

		OutState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
		if (!OutState.IsValid())
		{
			return false;
		}

		UE::MetaHuman::MeshOps::ReproduceBodyMesh(
			OutFixture.BodyMesh.Get(), OutFixture.BodyDnaMap, *OutState, OutState->GetVerticesAndVertexNormals(),
			ELodUpdateOption::All, /*bInUpdateDnaState*/ false, nullptr, nullptr);

		OutBaselineLod0 = SkelMeshToolTest::ReadLodModelVertices(OutFixture.BodyMesh.Get(), 0);
		if (OutBaselineLod0.IsEmpty())
		{
			AddError(TEXT("The normalized body mesh reported no LOD0 vertices"));
			return false;
		}
		return true;
	}

	/**
	 * A private face or body archetype DNA reader, read fresh from disk. Two ops make the shared
	 * readers unsafe to hand out:
	 * - BodyStateToDna writes through its base reader (FState::StateToDna is handed the base's
	 *   unwrapped DNA). Passing the shared Models->BodyArchetypeDna therefore silently corrupts it
	 *   for every later row, and for every later run in the same editor process. We observed rows
	 *   failing on a second run while passing on the first.
	 * - UpdateSkelMeshFromDNA installs the passed reader onto the mesh with EDNACopyPolicy::Alias, so
	 *   an apply leaves the working mesh holding a live handle onto whatever reader it was given. Any
	 *   later write through that mesh's DNA would reach the shared fixture.
	 * Any row that feeds a DNA reader into a mutating op must therefore own its reader.
	 *
	 * The reader owns its own data (no UObject, so no keep-alive or GC concern). This is deliberately
	 * not the UDNA-backed route Construction uses; a plain reader is all a base needs to be.
	 */
	TSharedPtr<IDNAReader> MakePrivateArchetypeDna(bool bInFace)
	{
		const TCHAR* What = bInFace ? TEXT("face") : TEXT("body");
		UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams Params;
		if (!UE::MetaHuman::SkelMeshToolTest::ResolveIdentityModelInitParams(Params))
		{
			AddError(FString::Printf(TEXT("Could not resolve the %s archetype DNA path for a private reader"), What));
			return nullptr;
		}
		const FString& DnaPath = bInFace ? Params.FaceArchetypeDnaPath : Params.BodyArchetypeDnaPath;
		if (DnaPath.IsEmpty())
		{
			AddError(FString::Printf(TEXT("Could not resolve the %s archetype DNA path for a private reader"), What));
			return nullptr;
		}

		TSharedPtr<IDNAReader> PrivateReader = ReadDNAFromFile(DnaPath, EDNADataLayer::All);
		if (!PrivateReader.IsValid())
		{
			AddError(FString::Printf(TEXT("Failed to read a private %s archetype DNA from '%s'"), What, *DnaPath));
			return nullptr;
		}
		return PrivateReader;
	}

	/**
	 * Archetype face state with gizmo 0 dragged +1cm in X. This is the premise edit of the face rows,
	 * and the drag shape every interactive face caller produces. Null (with an error) when the core rejects.
	 */
	TSharedPtr<FFaceState> MakeMovedFaceState(const FFaceState& InBase)
	{
		FVector3f OriginalPosition = FVector3f::ZeroVector;
		InBase.GetGizmoPosition(0, OriginalPosition);

		TSharedPtr<FFaceState> Moved = UE::MetaHuman::StateOps::SetGizmoPositionCore(
			InBase, 0, OriginalPosition + FVector3f(1.0f, 0.0f, 0.0f), /*bSymmetric*/ false, /*bEnforceBounds*/ false);
		if (!Moved.IsValid())
		{
			AddError(TEXT("SetGizmoPositionCore returned no state for the premise edit"));
		}
		return Moved;
	}

	/**
	 * Proves the premise that a modified state evaluates to different geometry than its base before any
	 * mesh assertion is drawn from it (a no-op fixture makes every row trivially green). InWhat is
	 * optional context appended to the premise label.
	 */
	bool AssertEvaluationsDiffer(const TCHAR* InWhat, const FMetaHumanRigEvaluatedState& InBase, const FMetaHumanRigEvaluatedState& InModified)
	{
		float MaxDelta = 0.0f;
		const bool bDiffer = UE::MetaHuman::SkelMeshToolTest::VerticesDiffer(InBase.Vertices, InModified.Vertices, ChangedTolerance, MaxDelta);
		const FString Context = (InWhat && *InWhat) ? FString::Printf(TEXT(" %s"), InWhat) : FString();
		TestTrue(FString::Printf(TEXT("PREMISE%s: the modified state evaluates to different vertices (max delta %f)"), *Context, MaxDelta), bDiffer);
		return bDiffer;
	}

	/**
	 * Working face and body fixture plus fresh archetype states: the shared preamble of the dual-mesh
	 * rows. Reports through AddError and returns false when any piece cannot be built.
	 */
	bool PrepareDualFixture(FFixture& OutFixture, TSharedPtr<FFaceState>& OutFaceState, TSharedPtr<FBodyState>& OutBodyState)
	{
		namespace SkelMeshToolTest = UE::MetaHuman::SkelMeshToolTest;

		OutFixture = SkelMeshToolTest::MakeWorkingMeshes(/*bInFace*/ true, /*bInBody*/ true);
		if (!OutFixture.HasFace() || !OutFixture.HasBody())
		{
			AddError(TEXT("Failed to build the working mesh fixture"));
			return false;
		}

		OutFaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
		OutBodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
		return OutFaceState.IsValid() && OutBodyState.IsValid();
	}

	/**
	 * Strips the DNA user data from InMesh and asserts it is gone. DNA travels as UDNAAssetUserData (the
	 * UDNA wrapper) with UDNAAsset as the legacy fallback inside GetDNAReader, so both are removed.
	 * Whichever one the importer attached, the premise must hold.
	 */
	bool StripDnaUserData(USkeletalMesh* InMesh)
	{
		InMesh->RemoveUserDataOfClass(UDNAAssetUserData::StaticClass());
		InMesh->RemoveUserDataOfClass(UDNAAsset::StaticClass());
		return TestFalse(TEXT("the DNA user data is gone"), USkelMeshDNAUtils::GetDNAReader(InMesh).IsValid());
	}

	/** LOD-model vertex baselines for every LOD above 0, indexed [LodIndex - 1]. */
	TArray<TArray<FVector3f>> ReadUpperLodBaselines(USkeletalMesh* InMesh)
	{
		TArray<TArray<FVector3f>> Baselines;
		const int32 LodCount = InMesh->GetLODNum();
		Baselines.Reserve(FMath::Max(LodCount - 1, 0));
		for (int32 LodIndex = 1; LodIndex < LodCount; ++LodIndex)
		{
			Baselines.Add(UE::MetaHuman::SkelMeshToolTest::ReadLodModelVertices(InMesh, LodIndex));
		}
		return Baselines;
	}

	/** The minimal physics asset the physics rows drive, built around a bone the state reports volumes for. */
	struct FPhysicsFixture
	{
		// Rooted: the asset lives in the transient package and nothing else keeps it alive across a GC.
		// The subobject pointers below are safe raw: they are outered to the asset and referenced
		// through its UPROPERTY arrays.
		TStrongObjectPtr<UPhysicsAsset> PhysicsAsset;
		USkeletalBodySetup* BodySetup = nullptr;
		UPhysicsConstraintTemplate* UserConstraint = nullptr;
		UPhysicsConstraintTemplate* UserConstraint0 = nullptr;
		UPhysicsConstraintTemplate* RegularConstraint = nullptr;
		FName VolumeBone;
		TArray<PhysicsBodyVolume> Volumes;
	};

	/**
	 * Builds the minimal physics asset: one sphyl, which claims volume 0, and two boxes. A second
	 * volume, if the state provides one, continues into the boxes at index 0; volumes fill the sphyls
	 * first, then the boxes. Also adds the two name-exempt user constraints and one regular constraint
	 * seeded with a deliberately wrong frame, so the snap is observable. The fixture is built around a
	 * bone the state reports volumes for, so a row cannot pass vacuously against a bone the state
	 * ignores (a premise assertion). Reports a warning-skip and returns false when no such bone exists.
	 *
	 * UpdatePhysicsAssetFromBodyState warns once per volume that exceeds the element capacity, so the
	 * expected-message count is registered here as InUpdatePassCount * excess.
	 */
	bool BuildPhysicsFixture(USkeletalMesh* InBodyMesh, const FBodyState& InState, int32 InUpdatePassCount, FPhysicsFixture& OutFixture)
	{
		OutFixture = FPhysicsFixture();
		for (const FMeshBoneInfo& BoneInfo : InBodyMesh->GetRefSkeleton().GetRawRefBoneInfo())
		{
			OutFixture.Volumes = InState.GetPhysicsBodyVolumes(BoneInfo.Name);
			if (!OutFixture.Volumes.IsEmpty())
			{
				OutFixture.VolumeBone = BoneInfo.Name;
				break;
			}
		}
		if (OutFixture.VolumeBone.IsNone())
		{
			AddWarning(TEXT("SKIPPED: the body state reports physics volumes for no skeleton bone; the physics rows cannot run."));
			return false;
		}
		AddInfo(FString::Printf(TEXT("Physics fixture bone '%s' with %d volume(s)"), *OutFixture.VolumeBone.ToString(), OutFixture.Volumes.Num()));

		OutFixture.PhysicsAsset.Reset(NewObject<UPhysicsAsset>(GetTransientPackage()));
		OutFixture.BodySetup = NewObject<USkeletalBodySetup>(OutFixture.PhysicsAsset.Get());
		OutFixture.BodySetup->BoneName = OutFixture.VolumeBone;
		FKSphylElem Sphyl;
		Sphyl.Radius = 1.0f;
		Sphyl.Length = 5.0f;
		OutFixture.BodySetup->AggGeom.SphylElems.Add(Sphyl);
		OutFixture.BodySetup->AggGeom.BoxElems.Add(FKBoxElem(1.0f));
		OutFixture.BodySetup->AggGeom.BoxElems.Add(FKBoxElem(1.0f));
		OutFixture.PhysicsAsset->SkeletalBodySetups.Add(OutFixture.BodySetup);

		// The exemption gates on two names. Both are present, so a regression dropping either is caught.
		OutFixture.UserConstraint = NewObject<UPhysicsConstraintTemplate>(OutFixture.PhysicsAsset.Get());
		OutFixture.UserConstraint->DefaultInstance.JointName = TEXT("UserConstraint");
		OutFixture.UserConstraint->DefaultInstance.SetRefPosition(EConstraintFrame::Frame1, FVector(1.0, 2.0, 3.0));
		OutFixture.PhysicsAsset->ConstraintSetup.Add(OutFixture.UserConstraint);

		OutFixture.UserConstraint0 = NewObject<UPhysicsConstraintTemplate>(OutFixture.PhysicsAsset.Get());
		OutFixture.UserConstraint0->DefaultInstance.JointName = TEXT("UserConstraint_0");
		OutFixture.UserConstraint0->DefaultInstance.SetRefPosition(EConstraintFrame::Frame1, FVector(7.0, 8.0, 9.0));
		OutFixture.PhysicsAsset->ConstraintSetup.Add(OutFixture.UserConstraint0);

		// A deliberately wrong ref position: the snap must overwrite it. Without this seed, the "regular
		// constraints get snapped" half of the exemption contract is unobservable. A guard that
		// exempted every constraint would pass the user-constraint checks alone.
		OutFixture.RegularConstraint = NewObject<UPhysicsConstraintTemplate>(OutFixture.PhysicsAsset.Get());
		OutFixture.RegularConstraint->DefaultInstance.JointName = OutFixture.VolumeBone;
		OutFixture.RegularConstraint->DefaultInstance.ConstraintBone1 = OutFixture.VolumeBone;
		OutFixture.RegularConstraint->DefaultInstance.ConstraintBone2 = OutFixture.VolumeBone;
		OutFixture.RegularConstraint->DefaultInstance.SetRefPosition(EConstraintFrame::Frame1, FVector(4.0, 5.0, 6.0));
		OutFixture.PhysicsAsset->ConstraintSetup.Add(OutFixture.RegularConstraint);

		const int32 ElementCapacity = OutFixture.BodySetup->AggGeom.SphylElems.Num() + OutFixture.BodySetup->AggGeom.BoxElems.Num();
		if (OutFixture.Volumes.Num() > ElementCapacity)
		{
			AddExpectedMessage(TEXT("has no sphyl/box element to receive it"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains,
				InUpdatePassCount * (OutFixture.Volumes.Num() - ElementCapacity));
			AddInfo(FString::Printf(TEXT("%d volume(s) for '%s' exceed the fixture's %d elements and are skipped with a warning each."),
				OutFixture.Volumes.Num() - ElementCapacity, *OutFixture.VolumeBone.ToString(), ElementCapacity));
		}
		return true;
	}

END_DEFINE_SPEC(FMetaHumanSkeletalMeshEditToolMeshOpsSpec)

void FMetaHumanSkeletalMeshEditToolMeshOpsSpec::Define()
{
	// Function-scope using directives: unity-build safe. Never put them at file scope.
	using namespace UE::MetaHuman;

	Describe("Fixture and data validation", [this]()
	{
		It("Resolve session-creation params", [this]()
		{
			UMetaHumanSkeletalMeshEditTool::FCreationParams Params;
			if (SkelMeshToolTest::ResolveCreationParams(Params))
			{
				TestTrue(TEXT("Face skeleton path"), Params.FaceSkeleton.IsValid());
				TestTrue(TEXT("Body skeleton path"), Params.BodySkeleton.IsValid());
				TestTrue(TEXT("Identity models"), Params.IdentityModels.IsValid());
			}
			else
			{
				AddInfo(TEXT("Session-creation params not resolvable (identity models or skeleton assets missing). Mesh-driven rows will fail with an error."));

				// Params resolution is a strict prerequisite of the mesh build, so the pristine pair must
				// also be unavailable. Otherwise the gate and the fixture disagree about what ran.
				TestNull(TEXT("Pristine meshes must be unavailable when params resolution fails"), (const void*)SkelMeshToolTest::GetSharedPristineMeshes());
			}
		});

		It("Pristine meshes satisfy every premise the suite relies on", [this]()
		{
			const SkelMeshToolTest::FPristineMeshes* Pristine = SkelMeshToolTest::GetSharedPristineMeshes();
			if (!Pristine)
			{
				AddWarning(TEXT("SKIPPED: the pristine mesh fixture is unavailable (content or DNA interchange missing), so its premises cannot be checked."));
				return;
			}

			USkeletalMesh* FaceMesh = Pristine->FaceMesh.Get();
			USkeletalMesh* BodyMesh = Pristine->BodyMesh.Get();

			// DNA user data is what ReproduceBodyMesh's DNA path, the in-place DNA update, and the
			// conform iteration all read. A fixture without it silently skips half the suite.
			TestTrue(TEXT("Face mesh carries DNA user data"), USkelMeshDNAUtils::GetDNAReader(FaceMesh).IsValid());
			TestTrue(TEXT("Body mesh carries DNA user data"), USkelMeshDNAUtils::GetDNAReader(BodyMesh).IsValid());

			TestTrue(TEXT("Face mesh has LOD0 vertices"), SkelMeshToolTest::ReadLodModelVertices(FaceMesh, 0).Num() > 0);
			TestTrue(TEXT("Body mesh has LOD0 vertices"), SkelMeshToolTest::ReadLodModelVertices(BodyMesh, 0).Num() > 0);
			TestTrue(TEXT("Face mesh has a ref pose"), SkelMeshToolTest::SnapshotRefPose(FaceMesh).Num() > 0);

			// Hard requirements, not info: the merge pairing needs face LODs up to 7 and body LODs up to 3,
			// and the LOD0Only rows need a second LOD on both meshes. Asserting the counts here keeps a
			// content regression from silently downgrading the merge/LOD rows into skip-warnings
			TestTrue(FString::Printf(TEXT("Face mesh has at least %d LODs for the merge pairing (has %d)"), MergeRequiredFaceLods, FaceMesh->GetLODNum()), FaceMesh->GetLODNum() >= MergeRequiredFaceLods);
			TestTrue(FString::Printf(TEXT("Body mesh has at least %d LODs for the merge pairing (has %d)"), MergeRequiredBodyLods, BodyMesh->GetLODNum()), BodyMesh->GetLODNum() >= MergeRequiredBodyLods);
		});
	});

	Describe("MeshOps", [this]()
	{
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

		Describe("Fixture data validation", [this]()
		{
			It("Fixture survives an op, releases, and garbage collects", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(true, true);
				if (!Fixture.HasFace() || !Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working mesh fixture"));
					return;
				}

				TWeakObjectPtr<USkeletalMesh> WeakFace = Fixture.FaceMesh.Get();
				TWeakObjectPtr<USkeletalMesh> WeakBody = Fixture.BodyMesh.Get();

				// Run one cheap read-shaped op so the GC assertion covers a mesh that has been through
				// the tier (an op that roots or leaks its inputs would only show up here).
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}
				TArray<FTransform> DebugBones;
				MeshOps::GetDebugBoneTransforms(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, *BodyState, DebugBones);
				TestTrue(TEXT("GetDebugBoneTransforms produced transforms for a valid body"), DebugBones.Num() > 0);

				// The DNA maps must be exclusively ours: a second holder inside the tier would be a stale
				// handle waiting to happen once the mesh is gone.
				TestTrue(TEXT("Face DNA map is uniquely held by the fixture"), Fixture.FaceDnaMap.GetSharedReferenceCount() == 1);
				TestTrue(TEXT("Body DNA map is uniquely held by the fixture"), Fixture.BodyDnaMap.GetSharedReferenceCount() == 1);

				Fixture.Release();
				CollectGarbage(RF_NoFlags);

				TestFalse(TEXT("Released face mesh was garbage collected"), WeakFace.IsValid());
				TestFalse(TEXT("Released body mesh was garbage collected"), WeakBody.IsValid());
			});

			It("Two concurrent fixtures do not cross-talk", [this]()
				{
					if (!SharedModels || !PristineMeshes)
					{
						return;
					}

					// The "new operation while another is open" shape: the tool supports multiple sessions, and
					// per-call mesh targets are the isolation boundary. An edit through A must never reach B.
					FFixture FixtureA;
					TSharedPtr<FFaceState> StateA;
					TArray<FVector3f> BaselineA;
					if (!PrepareFaceFixture(FixtureA, StateA, BaselineA))
					{
						return;
					}

					FFixture FixtureB;
					TSharedPtr<FFaceState> StateB;
					TArray<FVector3f> BaselineB;
					if (!PrepareFaceFixture(FixtureB, StateB, BaselineB))
					{
						return;
					}

					TSharedPtr<FFaceState> MovedA = MakeMovedFaceState(*StateA);
					if (!MovedA.IsValid())
					{
						return;
					}

					MeshOps::ReproduceFaceMesh(FixtureA.FaceMesh.Get(), FixtureA.FaceDnaMap, *MovedA, MovedA->Evaluate(), ELodUpdateOption::All, nullptr, nullptr);

					if (!TestTrue(TEXT("the edit landed on session A"),
						SkelMeshToolTest::VerticesDiffer(BaselineA, SkelMeshToolTest::ReadLodModelVertices(FixtureA.FaceMesh.Get(), 0), ChangedTolerance)))
					{
						return;
					}
					TestTrue(TEXT("Session B's mesh is byte-untouched"),
						SkelMeshToolTest::CompareVertices(BaselineB, SkelMeshToolTest::ReadLodModelVertices(FixtureB.FaceMesh.Get(), 0), UntouchedTolerance));
				});
		});

		Describe("Face reproduce", [this]()
		{
			It("ELodUpdateOption::LOD0Only modifies LOD0 and leaves the other LODs untouched", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FFaceState> BaseState;
				TArray<FVector3f> BaselineLod0;
				if (!PrepareFaceFixture(Fixture, BaseState, BaselineLod0))
				{
					return;
				}

				const int32 LodCount = Fixture.FaceMesh->GetLODNum();
				if (LodCount < 2)
				{
					AddWarning(TEXT("SKIPPED: the face mesh has a single LOD, so LOD0Only cannot be told apart from All."));
					return;
				}
				// Baselines for every LOD above 0: "Only" means every one of them stays byte-untouched, not
				// just a sampled one (a regression that widened the write to LOD1 would slip past a last-LOD sample).
				const TArray<TArray<FVector3f>> BaselineUpperLods = ReadUpperLodBaselines(Fixture.FaceMesh.Get());

				TSharedPtr<FFaceState> Moved = MakeMovedFaceState(*BaseState);
				if (!Moved.IsValid())
				{
					return;
				}
				const FMetaHumanRigEvaluatedState MovedEval = Moved->Evaluate();
				if (!AssertEvaluationsDiffer(TEXT(""), BaseState->Evaluate(), MovedEval))
				{
					return;
				}

				// The const contract: reproduction must not write back into the caller's state.
				const FSharedBuffer StateBefore = SkelMeshToolTest::SerializeFaceState(*Moved);

				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *Moved, MovedEval, ELodUpdateOption::LOD0Only, nullptr, nullptr);

				TestTrue(TEXT("LOD0 vertices moved"),
					SkelMeshToolTest::VerticesDiffer(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), ChangedTolerance));
				for (int32 LodIndex = 1; LodIndex < LodCount; ++LodIndex)
				{
					TestTrue(FString::Printf(TEXT("LOD%d vertices are byte-untouched under LOD0Only"), LodIndex),
						SkelMeshToolTest::CompareVertices(BaselineUpperLods[LodIndex - 1], SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), LodIndex), UntouchedTolerance));
				}

				TestTrue(TEXT("The input face state is byte-unchanged (const contract)"),
					SkelMeshToolTest::AreBuffersEqual(StateBefore, SkelMeshToolTest::SerializeFaceState(*Moved)));
			});

			It("ELodUpdateOption::All updates every LOD", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FFaceState> BaseState;
				TArray<FVector3f> BaselineLod0;
				if (!PrepareFaceFixture(Fixture, BaseState, BaselineLod0))
				{
					return;
				}

				const int32 LodCount = Fixture.FaceMesh->GetLODNum();
				if (LodCount < 2)
				{
					AddWarning(TEXT("SKIPPED: the face mesh has a single LOD."));
					return;
				}
				// Baselines for every LOD above 0: "All" means each one must follow the edit (a regression
				// that stopped short at some middle LOD would slip past a last-LOD sample).
				const TArray<TArray<FVector3f>> BaselineUpperLods = ReadUpperLodBaselines(Fixture.FaceMesh.Get());

				TSharedPtr<FFaceState> Moved = MakeMovedFaceState(*BaseState);
				if (!Moved.IsValid())
				{
					return;
				}
				const FMetaHumanRigEvaluatedState MovedEval = Moved->Evaluate();
				if (!AssertEvaluationsDiffer(TEXT(""), BaseState->Evaluate(), MovedEval))
				{
					return;
				}

				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *Moved, MovedEval, ELodUpdateOption::All, nullptr, nullptr);

				TestTrue(TEXT("LOD0 vertices moved"),
					SkelMeshToolTest::VerticesDiffer(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), ChangedTolerance));
				for (int32 LodIndex = 1; LodIndex < LodCount; ++LodIndex)
				{
					TestTrue(FString::Printf(TEXT("LOD%d vertices moved under All"), LodIndex),
						SkelMeshToolTest::VerticesDiffer(BaselineUpperLods[LodIndex - 1], SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), LodIndex), ChangedTolerance));
				}
			});

			It("Reproducing the same state twice is a no-op", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FFaceState> BaseState;
				TArray<FVector3f> BaselineLod0;
				if (!PrepareFaceFixture(Fixture, BaseState, BaselineLod0))
				{
					return;
				}

				TSharedPtr<FFaceState> Moved = MakeMovedFaceState(*BaseState);
				if (!Moved.IsValid())
				{
					return;
				}
				const FMetaHumanRigEvaluatedState MovedEval = Moved->Evaluate();

				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *Moved, MovedEval, ELodUpdateOption::All, nullptr, nullptr);
				const TArray<FVector3f> AfterFirst = SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0);

				// Premise: the first commit landed
				if (!TestTrue(TEXT("The first reproduce moved LOD0"),
					SkelMeshToolTest::VerticesDiffer(BaselineLod0, AfterFirst, ChangedTolerance)))
				{
					return;
				}

				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *Moved, MovedEval, ELodUpdateOption::All, nullptr, nullptr);
				TestTrue(TEXT("The second identical commit changed nothing"),
					SkelMeshToolTest::CompareVertices(AfterFirst, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), UntouchedTolerance));
			});

			It("Preview merged mesh description follows the face edit", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				// The preview merged head+body exists for fast outfit resizing during edits: when it is
				// passed to a reproduce (the trailing two parameters), UpdateLODModelVertexPositions mirrors
				// the face vertex writes into the merged mesh's mesh description through the mapping. Every
				// other row runs the null-preview path, so this is the only coverage of that branch.
				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(true, true);
				if (!Fixture.HasFace() || !Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working mesh fixture"));
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				// Normalize the face, then merge: the merged LOD0 pairs body LOD0 with face LOD1, and the
				// face-state overload routes the FaceVertexMap, so the reproduce below must cover LOD1 (All).
				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *FaceState, FaceState->Evaluate(), ELodUpdateOption::All, nullptr, nullptr);
				const TArray<FVector3f> FaceBaselineLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0);

				UE::MetaHuman::FMergedMeshMapping Mapping;
				USkeletalMesh* Merged = FMetaHumanCharacterMeshMerge::MergeHeadAndBody_CreateTransient(
					Fixture.FaceMesh.Get(), Fixture.BodyMesh.Get(), GetTransientPackage(), ELodUpdateOption::LOD0Only, &Mapping);
				if (!Merged || !Merged->HasMeshDescription(0))
				{
					AddError(TEXT("The transient merge (or its LOD0 mesh description) is unavailable, so the preview-merged path cannot be exercised."));
					return;
				}
				TStrongObjectPtr<USkeletalMesh> MergedOwner(Merged);

				const TArray<FVector3f> MergedBefore = SkelMeshToolTest::ReadMeshDescriptionVertices(Merged, 0);

				TSharedPtr<FFaceState> Moved = MakeMovedFaceState(*FaceState);
				if (!Moved.IsValid())
				{
					return;
				}
				const FMetaHumanRigEvaluatedState MovedEval = Moved->Evaluate();
				if (!AssertEvaluationsDiffer(TEXT(""), FaceState->Evaluate(), MovedEval))
				{
					return;
				}

				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *Moved, MovedEval, ELodUpdateOption::All, Merged, &Mapping);

				TestTrue(TEXT("The face mesh itself still moved"),
					SkelMeshToolTest::VerticesDiffer(FaceBaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), ChangedTolerance));
				TestTrue(TEXT("The merged preview's mesh description followed the face edit"),
					SkelMeshToolTest::VerticesDiffer(MergedBefore, SkelMeshToolTest::ReadMeshDescriptionVertices(Merged, 0), ChangedTolerance));
			});
		});

		Describe("Body reproduce", [this]()
		{
			It("ELodUpdateOption::LOD0Only, no DNA: vertices move, DNA and ref pose do not", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FBodyState> BaseState;
				TArray<FVector3f> BaselineLod0;
				if (!PrepareBodyFixture(Fixture, BaseState, BaselineLod0))
				{
					return;
				}

				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BaseState);
				if (!Reshaped.IsValid())
				{
					return;
				}
				const FMetaHumanRigEvaluatedState ReshapedEval = Reshaped->GetVerticesAndVertexNormals();

				const TArray<FVector3f> DnaBefore = SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get());
				const TArray<FTransform> RefPoseBefore = SkelMeshToolTest::SnapshotRefPose(Fixture.BodyMesh.Get());
				const int32 LastLod = Fixture.BodyMesh->GetLODNum() - 1;
				const TArray<FVector3f> BaselineLastLod = (LastLod >= 1) ? SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), LastLod) : TArray<FVector3f>();

				MeshOps::ReproduceBodyMesh(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, *Reshaped, ReshapedEval,
					ELodUpdateOption::LOD0Only, /*bInUpdateDnaState*/ false, nullptr, nullptr);

				TestTrue(TEXT("LOD0 vertices moved"),
					SkelMeshToolTest::VerticesDiffer(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), ChangedTolerance));
				TestTrue(TEXT("The mesh DNA user data is byte-untouched on the Minimal path"),
					SkelMeshToolTest::CompareVertices(DnaBefore, SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get()), UntouchedTolerance));

				// The "Only" half of LOD0Only: the top body LOD must be byte-untouched (proves the same
				// for the face path).
				if (LastLod >= 1)
				{
					TestTrue(FString::Printf(TEXT("Body LOD%d vertices are byte-untouched under LOD0Only"), LastLod),
						SkelMeshToolTest::CompareVertices(BaselineLastLod, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), LastLod), UntouchedTolerance));
				}

				// The neutral-joint pass is update-then-revert (only the head needs the joint update for
				// grooms), so its net effect on the ref skeleton must be zero.
				TestTrue(TEXT("The ref pose is restored (within tolerance) after the neutral-joint update/revert"),
					SkelMeshToolTest::RefPosesMatch(RefPoseBefore, SkelMeshToolTest::SnapshotRefPose(Fixture.BodyMesh.Get()), RefPoseTolerance));
			});

			It("ELodUpdateOption::All, with DNA: the mesh DNA is rewritten through the caller's shared map", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FBodyState> BaseState;
				TArray<FVector3f> BaselineLod0;
				if (!PrepareBodyFixture(Fixture, BaseState, BaselineLod0))
				{
					return;
				}

				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BaseState);
				if (!Reshaped.IsValid())
				{
					return;
				}
				const FMetaHumanRigEvaluatedState ReshapedEval = Reshaped->GetVerticesAndVertexNormals();

				const TArray<FVector3f> DnaBefore = SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get());

				MeshOps::ReproduceBodyMesh(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, *Reshaped, ReshapedEval,
					ELodUpdateOption::All, /*bInUpdateDnaState*/ true, nullptr, nullptr);

				TestTrue(TEXT("LOD0 vertices moved"),
					SkelMeshToolTest::VerticesDiffer(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), ChangedTolerance));
				TestTrue(TEXT("The mesh DNA user data was rewritten from the state on the Full path"),
					SkelMeshToolTest::VerticesDiffer(DnaBefore, SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get()), ChangedTolerance));
			});

			It("UpdateBodyMeshNeutralJointsFromState affects only the ref-pose", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FBodyState> BaseState;
				TArray<FVector3f> BaselineLod0;
				if (!PrepareBodyFixture(Fixture, BaseState, BaselineLod0))
				{
					return;
				}

				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BaseState);
				if (!Reshaped.IsValid())
				{
					return;
				}

				const TArray<FTransform> RefPoseBefore = SkelMeshToolTest::SnapshotRefPose(Fixture.BodyMesh.Get());
				const TArray<FVector3f> DnaBefore = SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get());

				// Limitation: update-then-revert and never-ran are indistinguishable on these channels, so an empty implementation also passes this row. 
				MeshOps::UpdateBodyMeshNeutralJointsFromState(Fixture.BodyMesh.Get(), *Reshaped);

				TestTrue(TEXT("Ref pose restored after the standalone neutral-joint update/revert"),
					SkelMeshToolTest::RefPosesMatch(RefPoseBefore, SkelMeshToolTest::SnapshotRefPose(Fixture.BodyMesh.Get()), RefPoseTolerance));
				TestTrue(TEXT("LOD0 vertices untouched"),
					SkelMeshToolTest::CompareVertices(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), UntouchedTolerance));
				TestTrue(TEXT("Mesh DNA untouched"),
					SkelMeshToolTest::CompareVertices(DnaBefore, SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get()), UntouchedTolerance));
			});

			It("Body mesh without DNA user data degrades to a warning, not a crash", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FBodyState> BaseState;
				TArray<FVector3f> BaselineLod0;
				if (!PrepareBodyFixture(Fixture, BaseState, BaselineLod0))
				{
					return;
				}

				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BaseState);
				if (!Reshaped.IsValid())
				{
					return;
				}
				const FMetaHumanRigEvaluatedState ReshapedEval = Reshaped->GetVerticesAndVertexNormals();

				if (!StripDnaUserData(Fixture.BodyMesh.Get()))
				{
					return;
				}

				// Expecting exactly one occurrence also proves the guard path (not some other fallback) ran.
				AddExpectedMessage(TEXT("Unable to update body DNA"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

				MeshOps::ReproduceBodyMesh(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, *Reshaped, ReshapedEval,
					ELodUpdateOption::All, /*bInUpdateDnaState*/ true, nullptr, nullptr);

				// The vertex update runs before the DNA branch, so the geometry still lands.
				TestTrue(TEXT("LOD0 vertices still moved despite the missing DNA"),
					SkelMeshToolTest::VerticesDiffer(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), ChangedTolerance));
			});

			It("Neutral-joint update degrades to a warning when no DNA is attached to the mesh", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(false, true);
				if (!Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working body fixture"));
					return;
				}
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				if (!StripDnaUserData(Fixture.BodyMesh.Get()))
				{
					return;
				}

				AddExpectedMessage(TEXT("Unable to update body DNA"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

				const TArray<FTransform> RefPoseBefore = SkelMeshToolTest::SnapshotRefPose(Fixture.BodyMesh.Get());
				MeshOps::UpdateBodyMeshNeutralJointsFromState(Fixture.BodyMesh.Get(), *BodyState);
				TestTrue(TEXT("Ref pose untouched after the guarded skip"),
					SkelMeshToolTest::RefPosesMatch(RefPoseBefore, SkelMeshToolTest::SnapshotRefPose(Fixture.BodyMesh.Get()), RefPoseTolerance));
			});
		});

		Describe("Rollback", [this]()
		{
			It("Reproducing the snapshot restores the geometry; a no-op rollback changes nothing", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FFaceState> Snapshot;
				TArray<FVector3f> BaselineLod0;
				if (!PrepareFaceFixture(Fixture, Snapshot, BaselineLod0))
				{
					return;
				}

				float MaxDelta = 0.0f;
				const FMetaHumanRigEvaluatedState SnapshotEval = Snapshot->Evaluate();

				// "Rollback without any operation": re-reproducing the unchanged snapshot must not move the mesh.
				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *Snapshot, SnapshotEval, ELodUpdateOption::All, nullptr, nullptr);
				const bool bNoOpRollbackClean = SkelMeshToolTest::CompareVertices(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), RestoredTolerance, MaxDelta);
				TestTrue(FString::Printf(TEXT("A rollback with no prior edit changes nothing (max delta %f)"), MaxDelta), bNoOpRollbackClean);

				// Drag (LOD0Only, the interactive shape) ...
				TSharedPtr<FFaceState> Moved = MakeMovedFaceState(*Snapshot);
				if (!Moved.IsValid())
				{
					return;
				}
				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *Moved, Moved->Evaluate(), ELodUpdateOption::LOD0Only, nullptr, nullptr);
				if (!TestTrue(TEXT("the edit moved LOD0"),
					SkelMeshToolTest::VerticesDiffer(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), ChangedTolerance)))
				{
					return;
				}

				// ... then the undo path re-commits the snapshot (asset tooling FFaceStateCommandChange shape).
				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *Snapshot, SnapshotEval, ELodUpdateOption::All, nullptr, nullptr);
				const bool bRestored = SkelMeshToolTest::CompareVertices(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), RestoredTolerance, MaxDelta);
				TestTrue(FString::Printf(TEXT("The snapshot re-commit restored the baseline (max delta %f)"), MaxDelta), bRestored);
			});
		});

		Describe("Face from body", [this]()
		{
			It("ReproduceFaceAfterBody with bUpdateNeutral=false never touches the face ref pose", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FFaceState> FaceState;
				TSharedPtr<FBodyState> BodyState;
				if (!PrepareDualFixture(Fixture, FaceState, BodyState))
				{
					return;
				}

				// Normalize the face to its archetype state, then set the face-from-body result the way
				// the UCLASS does. Setting the state is the caller's job; MeshOps only reproduces.
				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *FaceState, FaceState->Evaluate(), ELodUpdateOption::All, nullptr, nullptr);
				const TArray<FVector3f> BaselineLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0);

				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BodyState);
				if (!Reshaped.IsValid())
				{
					return;
				}

				const TSharedRef<FFaceState> NewFace = StateOps::FaceFromBodyCore(*FaceState, *Reshaped);
				const FMetaHumanRigEvaluatedState NewFaceEval = NewFace->Evaluate();
				if (!AssertEvaluationsDiffer(TEXT("(face-from-body against a reshaped body)"), FaceState->Evaluate(), NewFaceEval))
				{
					return;
				}

				const TArray<FTransform> FaceRefPoseBefore = SkelMeshToolTest::SnapshotRefPose(Fixture.FaceMesh.Get());

				MeshOps::ReproduceFaceAfterBody(Fixture.FaceMesh.Get(), Fixture.BodyMesh.Get(), Fixture.FaceDnaMap,
					*NewFace, NewFaceEval, ELodUpdateOption::All, /*bInUpdateNeutral*/ false, nullptr, nullptr);

				TestTrue(TEXT("The face followed the reshaped body"),
					SkelMeshToolTest::VerticesDiffer(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), ChangedTolerance));
				TestTrue(TEXT("The face ref pose is untouched (within tolerance) when bUpdateNeutral is false"),
					SkelMeshToolTest::RefPosesMatch(FaceRefPoseBefore, SkelMeshToolTest::SnapshotRefPose(Fixture.FaceMesh.Get()), RefPoseTolerance));
			});

			It("bUpdateNeutral=true pulls the bind pose from the (rebuilt) body", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FFaceState> FaceState;
				TSharedPtr<FBodyState> BodyState;
				if (!PrepareDualFixture(Fixture, FaceState, BodyState))
				{
					return;
				}
				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BodyState);
				if (!Reshaped.IsValid())
				{
					return;
				}

				// Rebuild the body Full first (the commit order: body then face-from-body), so the body
				// ref pose differs and the bind-pose pull has something to copy.
				const TArray<FTransform> BodyRefPoseBefore = SkelMeshToolTest::SnapshotRefPose(Fixture.BodyMesh.Get());
				MeshOps::ReproduceBodyMesh(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, *Reshaped, Reshaped->GetVerticesAndVertexNormals(),
					ELodUpdateOption::All, /*bInUpdateDnaState*/ true, nullptr, nullptr);
				if (!TestFalse(TEXT("the Full body rebuild changed the body ref pose"),
					SkelMeshToolTest::RefPosesMatch(BodyRefPoseBefore, SkelMeshToolTest::SnapshotRefPose(Fixture.BodyMesh.Get()), RefPoseTolerance)))
				{
					return;
				}

				const TSharedRef<FFaceState> NewFace = StateOps::FaceFromBodyCore(*FaceState, *Reshaped);
				const TArray<FTransform> FaceRefPoseBefore = SkelMeshToolTest::SnapshotRefPose(Fixture.FaceMesh.Get());

				MeshOps::ReproduceFaceAfterBody(Fixture.FaceMesh.Get(), Fixture.BodyMesh.Get(), Fixture.FaceDnaMap,
					*NewFace, NewFace->Evaluate(), ELodUpdateOption::All, /*bInUpdateNeutral*/ true, nullptr, nullptr);

				// UpdateBindPoseFromSource copies the body's raw local bone transforms into the face by bone
				// name, so the test is direct: after the pull, every shared face bone must equal the rebuilt
				// body's transform for that bone. A silently no-op'ing UpdateBindPose fails this whenever the
				// body rebuild moved any shared bone away from the face's prior pose.
				const FReferenceSkeleton& FaceRefSkeleton = Fixture.FaceMesh->GetRefSkeleton();
				const FReferenceSkeleton& BodyRefSkeleton = Fixture.BodyMesh->GetRefSkeleton();
				const TArray<FTransform>& BodyRawPose = BodyRefSkeleton.GetRawRefBonePose();
				const TArray<FTransform> FaceRawPoseAfter = SkelMeshToolTest::SnapshotRefPose(Fixture.FaceMesh.Get());

				int32 NumSharedBones = 0;
				bool bAnySharedBoneMovedOnBody = false;
				bool bAllSharedBonesMatchBody = true;
				for (int32 FaceBoneIndex = 0; FaceBoneIndex < FaceRefSkeleton.GetRawBoneNum(); ++FaceBoneIndex)
				{
					const FName BoneName = FaceRefSkeleton.GetRawRefBoneInfo()[FaceBoneIndex].Name;
					const int32 BodyBoneIndex = BodyRefSkeleton.FindRawBoneIndex(BoneName);
					if (BodyBoneIndex == INDEX_NONE)
					{
						continue;
					}
					++NumSharedBones;
					bAnySharedBoneMovedOnBody |= !BodyRawPose[BodyBoneIndex].Equals(FaceRefPoseBefore[FaceBoneIndex], RefPoseTolerance);
					bAllSharedBonesMatchBody &= FaceRawPoseAfter[FaceBoneIndex].Equals(BodyRawPose[BodyBoneIndex], RefPoseTolerance);
				}

				TestTrue(TEXT("The face and body skeletons share bones"), NumSharedBones > 0);
				TestTrue(TEXT("Every shared face bone matches the rebuilt body bind pose after the pull"), bAllSharedBonesMatchBody);
				if (!bAnySharedBoneMovedOnBody)
				{
					AddInfo(TEXT("The body rebuild left every shared joint at the face's prior pose, so the match assertion above could not distinguish the pull from a no-op on this fixture."));
				}
			});

			It("Each reproduce touches only its own mesh and never the caller's states", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FFaceState> FaceState;
				TSharedPtr<FBodyState> BodyState;
				if (!PrepareDualFixture(Fixture, FaceState, BodyState))
				{
					return;
				}

				TSharedPtr<FFaceState> MovedFace = MakeMovedFaceState(*FaceState);
				if (!MovedFace.IsValid())
				{
					return;
				}
				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BodyState);
				if (!Reshaped.IsValid())
				{
					return;
				}

				const FSharedBuffer FaceStateBefore = SkelMeshToolTest::SerializeFaceState(*MovedFace);
				const FSharedBuffer BodyStateBefore = SkelMeshToolTest::SerializeBodyState(*Reshaped);
				const TArray<FVector3f> BodyBefore = SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0);

				// Face reproduce: the body mesh is not even a parameter, but proving the isolation is what
				// makes composing the two per frame safe (drag loops interleave them).
				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *MovedFace, MovedFace->Evaluate(), ELodUpdateOption::LOD0Only, nullptr, nullptr);
				TestTrue(TEXT("The body mesh is byte-untouched by a face reproduce"),
					SkelMeshToolTest::CompareVertices(BodyBefore, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), UntouchedTolerance));

				const TArray<FVector3f> FaceAfterOwnEdit = SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0);
				MeshOps::ReproduceBodyMesh(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, *Reshaped, Reshaped->GetVerticesAndVertexNormals(), ELodUpdateOption::LOD0Only, false, nullptr, nullptr);
				TestTrue(TEXT("The face mesh is byte-untouched by a body reproduce"),
					SkelMeshToolTest::CompareVertices(FaceAfterOwnEdit, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), UntouchedTolerance));

				// Neither op may write back into the caller's states (both are const parameters; a hidden
				// const_cast would show up here).
				TestTrue(TEXT("The face state is byte-unchanged"),
					SkelMeshToolTest::AreBuffersEqual(FaceStateBefore, SkelMeshToolTest::SerializeFaceState(*MovedFace)));
				TestTrue(TEXT("The body state is byte-unchanged"),
					SkelMeshToolTest::AreBuffersEqual(BodyStateBefore, SkelMeshToolTest::SerializeBodyState(*Reshaped)));
			});
		});

		Describe("Neck adapt", [this]()
		{
			It("SnapshotNeckAdaptInputs reads without modifying, and AdaptNeckState copies without modifying", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				if (!SharedModels->CombinedArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared models carry no combined archetype DNA"));
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(true, true);
				if (!Fixture.HasFace() || !Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working mesh fixture"));
					return;
				}

				// LOD0Only pairing only needs body LOD0 + face LOD1, which the archetype meshes have.
				USkeletalMesh* Combined = FMetaHumanCharacterMeshMerge::MergeHeadAndBody_CreateTransient(
					Fixture.FaceMesh.Get(), Fixture.BodyMesh.Get(), GetTransientPackage(), ELodUpdateOption::LOD0Only);
				if (!Combined)
				{
					AddWarning(TEXT("SKIPPED: MergeHeadAndBody_CreateTransient failed (LOD pairing or geometry-script asset creation unavailable)."));
					return;
				}
				TStrongObjectPtr<USkeletalMesh> CombinedOwner(Combined);

				// Premise: the snapshot reads the imported model and the LOD0 mesh description, and the
				// transient merge path is documented as building an incomplete mesh. Prove both pieces
				// exist before drawing conclusions.
				const FSkeletalMeshModel* CombinedModel = Combined->GetImportedModel();
				if (!CombinedModel || CombinedModel->LODModels.IsEmpty() || !Combined->HasMeshDescription(0))
				{
					AddWarning(TEXT("SKIPPED: the transient merged mesh lacks an imported model or LOD0 mesh description, so SnapshotNeckAdaptInputs cannot be fed safely. Real callers pass complete MHC content meshes."));
					return;
				}

				// The transient merge stores geometry ONLY in the mesh description: AddLODFromMeshDescription
				// adds an EMPTY FSkeletalMeshLODModel (no sections, so no soft vertices) alongside it. The
				// LOD-model channel therefore reads empty here, and CompareVertices refuses empty reads as a
				// double read failure -- observe the channel that actually carries the transient data.
				const TArray<FVector3f> CombinedVertsBefore = SkelMeshToolTest::ReadMeshDescriptionVertices(Combined, 0);
				if (!TestTrue(TEXT("The combined mesh has LOD0 mesh-description vertices"), !CombinedVertsBefore.IsEmpty()))
				{
					return;
				}

				const MeshOps::FNeckAdaptInputs Inputs = MeshOps::SnapshotNeckAdaptInputs(Combined, SharedModels->CombinedArchetypeDna.ToSharedRef());

				const int32 JointCount = SharedModels->CombinedArchetypeDna->GetJointCount();
				TestTrue(TEXT("Snapshot produced body joints"), Inputs.BodyJoints.Num() > 0);
				TestTrue(FString::Printf(TEXT("Body joints (%d) do not exceed the combined DNA joint count (%d)"), Inputs.BodyJoints.Num(), JointCount),
					Inputs.BodyJoints.Num() <= JointCount);
				TestEqual(TEXT("Combined vertices match the LOD0 mesh description"),
					Inputs.CombinedVertices.Num(), Combined->GetMeshDescription(0)->Vertices().Num());

				TestTrue(TEXT("Snapshotting left the combined mesh byte-untouched"),
					SkelMeshToolTest::CompareVertices(CombinedVertsBefore, SkelMeshToolTest::ReadMeshDescriptionVertices(Combined, 0), UntouchedTolerance));

				// AdaptNeckState is pure state math over the snapshot: new state out, input untouched.
				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}
				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*FaceState);

				const TSharedRef<FFaceState> Adapted = MeshOps::AdaptNeckState(*FaceState, Inputs);

				TestTrue(TEXT("The input face state is byte-unchanged"),
					SkelMeshToolTest::AreBuffersEqual(FaceBefore, SkelMeshToolTest::SerializeFaceState(*FaceState)));
				TestFalse(TEXT("AdaptNeckState returned a distinct state object"), &Adapted.Get() == FaceState.Get());
				if (!SkelMeshToolTest::BuffersDiffer(FaceBefore, SkelMeshToolTest::SerializeFaceState(*Adapted)))
				{
					// Against an archetype-shaped combined mesh the adapt may be a near-identity: report it
					// instead of pinning either outcome (characterize, don't pin).
					AddInfo(TEXT("AdaptNeckState returned a byte-identical state for the archetype-shaped inputs (identity adapt)."));
				}
			});
		});

		Describe("DNA apply", [this]()
		{
			It("UpdateBodyMeshFromDnaInPlace writes DNA, joints and base mesh for compatible DNA", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FBodyState> BaseState;
				TArray<FVector3f> BaselineLod0;
				if (!PrepareBodyFixture(Fixture, BaseState, BaselineLod0))
				{
					return;
				}

				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BaseState);
				if (!Reshaped.IsValid())
				{
					return;
				}

				// A different but compatible body DNA, produced the way the body-commit path produces one
				// (BodyState -> DNA over the archetype base). The base is private to this row:
				// BodyStateToDna writes through it, and the shared archetype must not be corrupted.
				TSharedPtr<IDNAReader> PrivateBaseDna = MakePrivateArchetypeDna(/*bInFace*/ false);
				if (!PrivateBaseDna.IsValid())
				{
					return;
				}
				TSharedPtr<IDNAReader> StateDna = StateOps::BodyStateToDna(*Reshaped, PrivateBaseDna);
				if (!StateDna.IsValid())
				{
					AddError(TEXT("BodyStateToDna returned no reader for the reshaped state"));
					return;
				}

				const TArray<FVector3f> DnaBefore = SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get());
				if (!TestTrue(TEXT("The state DNA differs from the DNA on the mesh"),
					SkelMeshToolTest::VerticesDiffer(DnaBefore, SkelMeshToolTest::ReadDnaLod0Vertices(StateDna), ChangedTolerance)))
				{
					return;
				}

				const bool bUpdated = MeshOps::UpdateBodyMeshFromDnaInPlace(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, StateDna.ToSharedRef());

				TestTrue(TEXT("The in-place update reported success"), bUpdated);
				TestTrue(TEXT("The mesh DNA user data was rewritten"),
					SkelMeshToolTest::VerticesDiffer(DnaBefore, SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get()), ChangedTolerance));
				// This variant sets EUpdateFlags::BaseMesh, so the LOD geometry must follow the DNA.
				TestTrue(TEXT("The base mesh followed the DNA"),
					SkelMeshToolTest::VerticesDiffer(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), ChangedTolerance));
			});

			It("Incompatible DNA is rejected with no partial write on any channel", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FBodyState> BaseState;
				TArray<FVector3f> BaselineLod0;
				if (!PrepareBodyFixture(Fixture, BaseState, BaselineLod0))
				{
					return;
				}

				const TArray<FVector3f> DnaBefore = SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get());
				const TArray<FTransform> RefPoseBefore = SkelMeshToolTest::SnapshotRefPose(Fixture.BodyMesh.Get());

				// Face DNA against a body mesh: the compatibility guard logs the joint mismatch and refuses.
				// Occurrences=0 (at-least-once, count unpinned)
				AddExpectedMessage(TEXT("Joint count mismatch"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
				const bool bUpdated = MeshOps::UpdateBodyMeshFromDnaInPlace(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, SharedModels->FaceArchetypeDna.ToSharedRef());

				TestFalse(TEXT("The incompatible update reported failure"), bUpdated);

				// Failure must not half-write: geometry, DNA and ref pose all stay byte-identical. Returning
				// false while having changed the mesh is the "reports failure but broke the invariants"
				// variant of the failure mode the observable-side-effect rule targets.
				TestTrue(TEXT("LOD0 vertices untouched after the rejected update"),
					SkelMeshToolTest::CompareVertices(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), UntouchedTolerance));
				TestTrue(TEXT("Mesh DNA untouched after the rejected update"),
					SkelMeshToolTest::CompareVertices(DnaBefore, SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get()), UntouchedTolerance));
				TestTrue(TEXT("Ref pose untouched after the rejected update"),
					SkelMeshToolTest::RefPosesMatch(RefPoseBefore, SkelMeshToolTest::SnapshotRefPose(Fixture.BodyMesh.Get()), RefPoseTolerance));
			});

			It("ApplyDnaToFaceMeshJointsOnly self-apply smoke (base-mesh omission is unprovable in-tier)", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FFaceState> UnusedBaseState;      // required out-param; this smoke row derives nothing from it
				TArray<FVector3f> UnusedBaselineLod0;        // required out-param; the rebuild below re-chunks vertices, so it is incomparable
				if (!PrepareFaceFixture(Fixture, UnusedBaseState, UnusedBaselineLod0))
				{
					return;
				}

				// LIMITATION: there is no face-state-to-DNA transform (BodyStateToDna has no face sibling),
				// so the only in-tier DNA compatible with the face mesh is its own archetype.
				TSharedPtr<IDNAReader> PrivateFaceDna = MakePrivateArchetypeDna(/*bInFace*/ true);
				if (!PrivateFaceDna.IsValid())
				{
					return;
				}
				MeshOps::ApplyDnaToFaceMeshJointsOnly(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, PrivateFaceDna.ToSharedRef());

				// UpdateSkelMeshFromDNA always resyncs the map through a full mesh rebuild (PostEditChange),
				// which can reorder and resize the render vertices for any flag combination, not only when
				// BaseMesh is set -- so the pre-apply baseline is incomparable and the smoke reads a fresh capture.
				const TArray<FVector3f> AfterApplyLod0 = SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0);
				TestTrue(TEXT("The mesh still has LOD0 vertices after the joints-only apply"), AfterApplyLod0.Num() > 0);
				TestTrue(TEXT("The mesh still carries readable DNA"), USkelMeshDNAUtils::GetDNAReader(Fixture.FaceMesh.Get()).IsValid());
			});

			It("UpdateBodyMeshFromDnaForBuild writes geometry, DNA and the mesh description", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FBodyState> BaseState;
				TArray<FVector3f> BaselineLod0;
				if (!PrepareBodyFixture(Fixture, BaseState, BaselineLod0))
				{
					return;
				}

				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BaseState);
				if (!Reshaped.IsValid())
				{
					return;
				}

				// A private base, for the same reason as above: BodyStateToDna writes through it.
				TSharedPtr<IDNAReader> PrivateBaseDna = MakePrivateArchetypeDna(/*bInFace*/ false);
				if (!PrivateBaseDna.IsValid())
				{
					return;
				}
				TSharedPtr<IDNAReader> StateDna = StateOps::BodyStateToDna(*Reshaped, PrivateBaseDna);
				if (!StateDna.IsValid())
				{
					AddError(TEXT("BodyStateToDna returned no reader for the reshaped state"));
					return;
				}

				const TArray<FVector3f> DnaBefore = SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get());
				const TArray<FVector3f> DescriptionBefore = SkelMeshToolTest::ReadMeshDescriptionVertices(Fixture.BodyMesh.Get(), 0);
				if (!TestTrue(TEXT("the fixture mesh has readable LOD0 description vertices"), !DescriptionBefore.IsEmpty()))
				{
					return;
				}

				MeshOps::UpdateBodyMeshFromDnaForBuild(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, StateDna.ToSharedRef(), *Reshaped);

				float MaxDelta = 0.0f;
				TestTrue(TEXT("LOD0 vertices moved"),
					SkelMeshToolTest::VerticesDiffer(BaselineLod0, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), ChangedTolerance));
				TestTrue(TEXT("Mesh DNA was rewritten"),
					SkelMeshToolTest::VerticesDiffer(DnaBefore, SkelMeshToolTest::ReadMeshDnaVertices(Fixture.BodyMesh.Get()), ChangedTolerance));
				// The build path commits the updated LOD model into the mesh description before asset save.
				const bool bDescriptionFollowed = SkelMeshToolTest::VerticesDiffer(DescriptionBefore, SkelMeshToolTest::ReadMeshDescriptionVertices(Fixture.BodyMesh.Get(), 0), ChangedTolerance, MaxDelta);
				TestTrue(FString::Printf(TEXT("The mesh description followed the build update (max delta %f)"), MaxDelta), bDescriptionFollowed);
			});
		});

		Describe("Conform iteration", [this]()
		{
			It("Single iteration writes LOD0 of both meshes and returns debug bones", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FFaceState> FaceState;
				TSharedPtr<FBodyState> BodyState;
				if (!PrepareDualFixture(Fixture, FaceState, BodyState))
				{
					return;
				}

				// Normalize both meshes, then build a different iteration payload: a moved face and
				// a reshaped body, exactly what an autorig iteration hands back.
				MeshOps::ReproduceFaceMesh(Fixture.FaceMesh.Get(), Fixture.FaceDnaMap, *FaceState, FaceState->Evaluate(), ELodUpdateOption::All, nullptr, nullptr);
				MeshOps::ReproduceBodyMesh(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, *BodyState, BodyState->GetVerticesAndVertexNormals(), ELodUpdateOption::All, false, nullptr, nullptr);
				const TArray<FVector3f> FaceBaseline = SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0);
				const TArray<FVector3f> BodyBaseline = SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0);
				const int32 FaceLastLod = Fixture.FaceMesh->GetLODNum() - 1;
				const int32 BodyLastLod = Fixture.BodyMesh->GetLODNum() - 1;
				const TArray<FVector3f> FaceLastBaseline = (FaceLastLod >= 1) ? SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), FaceLastLod) : TArray<FVector3f>();
				const TArray<FVector3f> BodyLastBaseline = (BodyLastLod >= 1) ? SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), BodyLastLod) : TArray<FVector3f>();

				TSharedPtr<FFaceState> MovedFace = MakeMovedFaceState(*FaceState);
				if (!MovedFace.IsValid())
				{
					return;
				}
				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BodyState);
				if (!Reshaped.IsValid())
				{
					return;
				}

				TArray<FVector3f> JointTranslations;
				TArray<FRotator3f> JointRotations;
				Reshaped->GetNeutralJointTransforms(Reshaped->CopyComponentPose(), JointTranslations, JointRotations);
				if (!TestTrue(TEXT("the body state yields joint transforms"), JointTranslations.Num() > 0 && JointTranslations.Num() == JointRotations.Num()))
				{
					return;
				}

				TArray<FTransform> DebugBones;
				const bool bResult = MeshOps::UpdateMeshesFromConformIteration(
					Fixture.FaceMesh.Get(), Fixture.BodyMesh.Get(), Fixture.FaceDnaMap, Fixture.BodyDnaMap,
					*MovedFace, *Reshaped,
					Reshaped->GetVerticesAndVertexNormals(), MovedFace->Evaluate(),
					JointTranslations, JointRotations, DebugBones);

				TestTrue(TEXT("The iteration reported success"), bResult);
				TestTrue(TEXT("Debug bone transforms were produced"), DebugBones.Num() > 0);
				AddInfo(FString::Printf(TEXT("Debug bones: %d for %d state joints"), DebugBones.Num(), JointTranslations.Num()));

				TestTrue(TEXT("Body LOD0 moved"),
					SkelMeshToolTest::VerticesDiffer(BodyBaseline, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), ChangedTolerance));
				TestTrue(TEXT("Face LOD0 moved"),
					SkelMeshToolTest::VerticesDiffer(FaceBaseline, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), ChangedTolerance));

				// The iteration is hard-coded LOD0Only in the tier: the top LODs must be byte-untouched.
				if (FaceLastLod >= 1)
				{
					TestTrue(FString::Printf(TEXT("Face LOD%d is byte-untouched (the iteration is LOD0Only)"), FaceLastLod),
						SkelMeshToolTest::CompareVertices(FaceLastBaseline, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), FaceLastLod), UntouchedTolerance));
				}
				if (BodyLastLod >= 1)
				{
					TestTrue(FString::Printf(TEXT("Body LOD%d is byte-untouched (the iteration is LOD0Only)"), BodyLastLod),
						SkelMeshToolTest::CompareVertices(BodyLastBaseline, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), BodyLastLod), UntouchedTolerance));
				}
			});

			It("Body with no DNA fails the iteration before any write", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture;
				TSharedPtr<FFaceState> FaceState;
				TSharedPtr<FBodyState> BodyState;
				if (!PrepareDualFixture(Fixture, FaceState, BodyState))
				{
					return;
				}

				if (!StripDnaUserData(Fixture.BodyMesh.Get()))
				{
					return;
				}

				const TArray<FVector3f> FaceBefore = SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0);
				const TArray<FVector3f> BodyBefore = SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0);

				TArray<FVector3f> JointTranslations;
				TArray<FRotator3f> JointRotations;
				BodyState->GetNeutralJointTransforms(BodyState->CopyComponentPose(), JointTranslations, JointRotations);

				// The guard logs its refusal (the companion of the reset-on-entry out-param contract below).
				AddExpectedMessage(TEXT("Unable to update meshes from conform iteration"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

				// Pre-seed the out-array: the contract is reset-on-entry, so the failed iteration must hand back an empty array
				TArray<FTransform> DebugBones;
				DebugBones.Add(FTransform::Identity);

				const bool bResult = MeshOps::UpdateMeshesFromConformIteration(
					Fixture.FaceMesh.Get(), Fixture.BodyMesh.Get(), Fixture.FaceDnaMap, Fixture.BodyDnaMap,
					*FaceState, *BodyState,
					BodyState->GetVerticesAndVertexNormals(), FaceState->Evaluate(),
					JointTranslations, JointRotations, DebugBones);

				TestFalse(TEXT("The iteration reported failure for a DNA-less body"), bResult);

				TestTrue(TEXT("The face mesh is byte-untouched (the guard runs before any write)"),
					SkelMeshToolTest::CompareVertices(FaceBefore, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), UntouchedTolerance));
				TestTrue(TEXT("The body mesh is byte-untouched"),
					SkelMeshToolTest::CompareVertices(BodyBefore, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), UntouchedTolerance));

				TestTrue(TEXT("The out-array is empty after the failed iteration (reset-on-entry contract)"), DebugBones.IsEmpty());
			});

			It("GetDebugBoneTransforms produces transforms and preserves the shared map object", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(false, true);
				if (!Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working body fixture"));
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				// The joint-mapping refresh is an explicit change to the shared map. Pass-by-value makes
				// pointer identity vacuous, so prove the refreshed map is still fully usable instead: a
				// second call through it must produce identical transforms.
				TArray<FTransform> DebugBones;
				MeshOps::GetDebugBoneTransforms(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, *BodyState, DebugBones);

				TestTrue(TEXT("Debug bone transforms were produced"), DebugBones.Num() > 0);

				TArray<FTransform> DebugBonesSecond;
				MeshOps::GetDebugBoneTransforms(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, *BodyState, DebugBonesSecond);
				if (TestEqual(TEXT("A second call through the refreshed map produces the same transform count"), DebugBonesSecond.Num(), DebugBones.Num()))
				{
					bool bSameTransforms = true;
					for (int32 BoneIndex = 0; BoneIndex < DebugBones.Num(); ++BoneIndex)
					{
						bSameTransforms &= DebugBones[BoneIndex].Equals(DebugBonesSecond[BoneIndex], 1.0e-6);
					}
					TestTrue(TEXT("A second call through the refreshed map produces identical transforms"), bSameTransforms);
				}
			});

			It("GetDebugBoneTransforms: body with no DNA emits a warning and an empty debug-bone array", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(false, true);
				if (!Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working body fixture"));
					return;
				}
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				if (!StripDnaUserData(Fixture.BodyMesh.Get()))
				{
					return;
				}

				AddExpectedMessage(TEXT("Unable to compute debug bone transforms"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

				// Pre-seed: the out-array must be reset on entry, not merely left unwritten.
				TArray<FTransform> DebugBones;
				DebugBones.Add(FTransform::Identity);
				MeshOps::GetDebugBoneTransforms(Fixture.BodyMesh.Get(), Fixture.BodyDnaMap, *BodyState, DebugBones);
				TestTrue(TEXT("The out-array is empty after the guarded skip"), DebugBones.IsEmpty());
			});
		});

		Describe("Physics update", [this]()
		{
			It("Body volumes drive the sphyl and box elements", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(false, true);
				if (!Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working body fixture"));
					return;
				}

				TSharedPtr<FBodyState> BaseState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BaseState.IsValid())
				{
					return;
				}
				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BaseState);
				if (!Reshaped.IsValid())
				{
					return;
				}

				FPhysicsFixture Physics;
				if (!BuildPhysicsFixture(Fixture.BodyMesh.Get(), *Reshaped, /*InUpdatePassCount*/ 1, Physics))
				{
					return;
				}

				MeshOps::UpdatePhysicsAssetFromBodyState(Physics.PhysicsAsset.Get(), *Reshaped);

				// Volume 0 lands on the sphyl: its transform is set to the volume center verbatim.
				const FKSphylElem& UpdatedSphyl = Physics.BodySetup->AggGeom.SphylElems[0];
				TestTrue(FString::Printf(TEXT("Sphyl 0 was moved to the volume center (%s vs %s)"),
					*UpdatedSphyl.GetTransform().GetTranslation().ToString(), *Physics.Volumes[0].Center.ToString()),
					UpdatedSphyl.GetTransform().GetTranslation().Equals(Physics.Volumes[0].Center, 1.0e-3));

				// The sphyl started at the identity transform, so the axis-selection branch is the Z one. The
				// expected sizes are derived from the producer's semantics rather than transcribed from the
				// implementation: Titan reports Extent as a full size (boxMax - boxMin in
				// MetaHumanCreatorBodyAPI::GetPhysicsBodyBoundingBox). The capsule radius is therefore half
				// the larger horizontal size, and the cylinder length is the vertical size minus both
				// hemisphere caps. Idempotence (its own row below) cannot catch a consistently wrong
				// formula; this can.
				{
					const FVector Extent = Physics.Volumes[0].Extent;
					const float ExpectedRadius = static_cast<float>(FMath::Max(FMath::Abs(Extent.X), FMath::Abs(Extent.Y)) * 0.5);
					const float ExpectedLength = static_cast<float>(FMath::Max(FMath::Abs(Extent.Z) - (2.0 * ExpectedRadius), 0.0));
					TestTrue(FString::Printf(TEXT("Sphyl 0 radius follows the volume extent (%f vs expected %f)"), UpdatedSphyl.Radius, ExpectedRadius),
						FMath::IsNearlyEqual(UpdatedSphyl.Radius, ExpectedRadius, 1.0e-3f));
					TestTrue(FString::Printf(TEXT("Sphyl 0 length follows the volume extent (%f vs expected %f)"), UpdatedSphyl.Length, ExpectedLength),
						FMath::IsNearlyEqual(UpdatedSphyl.Length, ExpectedLength, 1.0e-3f));
				}

				if (Physics.Volumes.Num() > 1)
				{
					// Volume 1: the single sphyl consumed volume 0, so the boxes continue at index 0 (the box
					// index is offset by the sphyl count, which keeps the leading boxes reachable).
					const FKBoxElem& UpdatedBox = Physics.BodySetup->AggGeom.BoxElems[0];
					TestTrue(TEXT("Box 0 extents follow volume 1 (Titan Extent and FKBoxElem are both full sizes)"),
						FVector(UpdatedBox.X, UpdatedBox.Y, UpdatedBox.Z).Equals(Physics.Volumes[1].Extent, 1.0e-3));
					TestTrue(FString::Printf(TEXT("Box 0 was moved to the volume center (%s vs %s)"),
						*UpdatedBox.GetTransform().GetTranslation().ToString(), *Physics.Volumes[1].Center.ToString()),
						UpdatedBox.GetTransform().GetTranslation().Equals(Physics.Volumes[1].Center, 1.0e-3));
				}
				else
				{
					AddInfo(TEXT("The state reports a single volume for the fixture bone, so the box branch was not exercised in this run."));
				}
				if (Physics.Volumes.Num() == 2)
				{
					// Volumes exhausted before the second box: it must keep its authored 1x1x1 size.
					const FKBoxElem& UntouchedBox = Physics.BodySetup->AggGeom.BoxElems[1];
					TestTrue(TEXT("Box 1 is untouched when the volumes are exhausted before it"),
						UntouchedBox.X == 1.0f && UntouchedBox.Y == 1.0f && UntouchedBox.Z == 1.0f);
				}
			});

			It("User constraints are exempt from the snap by name", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(false, true);
				if (!Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working body fixture"));
					return;
				}

				TSharedPtr<FBodyState> BaseState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BaseState.IsValid())
				{
					return;
				}
				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BaseState);
				if (!Reshaped.IsValid())
				{
					return;
				}

				FPhysicsFixture Physics;
				if (!BuildPhysicsFixture(Fixture.BodyMesh.Get(), *Reshaped, /*InUpdatePassCount*/ 1, Physics))
				{
					return;
				}

				const FTransform UserFrameBefore = Physics.UserConstraint->DefaultInstance.GetRefFrame(EConstraintFrame::Frame1);
				const FTransform User0FrameBefore = Physics.UserConstraint0->DefaultInstance.GetRefFrame(EConstraintFrame::Frame1);
				const FTransform RegularFrameBefore = Physics.RegularConstraint->DefaultInstance.GetRefFrame(EConstraintFrame::Frame1);

				MeshOps::UpdatePhysicsAssetFromBodyState(Physics.PhysicsAsset.Get(), *Reshaped);

				TestTrue(TEXT("The user constraint frame is untouched"),
					Physics.UserConstraint->DefaultInstance.GetRefFrame(EConstraintFrame::Frame1).Equals(UserFrameBefore, 1.0e-6));
				TestTrue(TEXT("The UserConstraint_0 frame is untouched (the second exempt name)"),
					Physics.UserConstraint0->DefaultInstance.GetRefFrame(EConstraintFrame::Frame1).Equals(User0FrameBefore, 1.0e-6));
				TestFalse(TEXT("The regular constraint frame was snapped (the exemption is name-gated, not blanket)"),
					Physics.RegularConstraint->DefaultInstance.GetRefFrame(EConstraintFrame::Frame1).Equals(RegularFrameBefore, 1.0e-6));
			});

			It("A second update pass is a no-op on the element geometry", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(false, true);
				if (!Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working body fixture"));
					return;
				}

				TSharedPtr<FBodyState> BaseState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BaseState.IsValid())
				{
					return;
				}
				TSharedPtr<FBodyState> Reshaped = SkelMeshToolTest::RequireDistinctPreset(*this, *BaseState);
				if (!Reshaped.IsValid())
				{
					return;
				}

				FPhysicsFixture Physics;
				if (!BuildPhysicsFixture(Fixture.BodyMesh.Get(), *Reshaped, /*InUpdatePassCount*/ 2, Physics))
				{
					return;
				}

				// The update derives everything from the state, so a second pass must land on exactly the
				// same element geometry (the double-commit shape).
				MeshOps::UpdatePhysicsAssetFromBodyState(Physics.PhysicsAsset.Get(), *Reshaped);
				const FTransform SphylAfterFirst = Physics.BodySetup->AggGeom.SphylElems[0].GetTransform();
				const float RadiusAfterFirst = Physics.BodySetup->AggGeom.SphylElems[0].Radius;
				const float LengthAfterFirst = Physics.BodySetup->AggGeom.SphylElems[0].Length;

				MeshOps::UpdatePhysicsAssetFromBodyState(Physics.PhysicsAsset.Get(), *Reshaped);
				TestTrue(TEXT("A second pass is idempotent on the sphyl transform"),
					Physics.BodySetup->AggGeom.SphylElems[0].GetTransform().Equals(SphylAfterFirst, 1.0e-6));
				TestTrue(TEXT("A second pass is idempotent on the sphyl size"),
					FMath::IsNearlyEqual(Physics.BodySetup->AggGeom.SphylElems[0].Radius, RadiusAfterFirst, 1.0e-6f) &&
					FMath::IsNearlyEqual(Physics.BodySetup->AggGeom.SphylElems[0].Length, LengthAfterFirst, 1.0e-6f));
			});
		});

		Describe("Combined face and body mesh", [this]()
		{
			It("The merge produces a combined asset without changing its inputs", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(true, true);
				if (!Fixture.HasFace() || !Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working mesh fixture"));
					return;
				}

				// The asset merge (what MeshOps forwards to) uses the full body/face LOD pairing.
				// Premise-check the LOD counts rather than let the merge fail opaquely.
				if (Fixture.FaceMesh->GetLODNum() < MergeRequiredFaceLods || Fixture.BodyMesh->GetLODNum() < MergeRequiredBodyLods)
				{
					AddWarning(FString::Printf(TEXT("SKIPPED: the merge LOD pairing needs face>=%d/body>=%d LODs, fixture has %d/%d."),
						MergeRequiredFaceLods, MergeRequiredBodyLods, Fixture.FaceMesh->GetLODNum(), Fixture.BodyMesh->GetLODNum()));
					return;
				}
				if (!Fixture.FaceMesh->HasMeshDescription(1) || !Fixture.BodyMesh->HasMeshDescription(0))
				{
					AddWarning(TEXT("SKIPPED: the fixture meshes lack the mesh descriptions the merge reads."));
					return;
				}

				const TArray<FVector3f> FaceBefore = SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0);
				const TArray<FVector3f> BodyBefore = SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0);

				const FString AssetPath = FString::Printf(TEXT("/Temp/MetaHumanTechToolsTests/Combined_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
				USkeletalMesh* Combined = MeshOps::CreateCombinedFaceAndBodyMesh(Fixture.FaceMesh.Get(), Fixture.BodyMesh.Get(), AssetPath);

				if (!TestNotNull(TEXT("The merge produced a combined mesh"), Combined))
				{
					return;
				}
				TStrongObjectPtr<USkeletalMesh> CombinedOwner(Combined);

				TestTrue(TEXT("The combined mesh is a distinct object"), Combined != Fixture.FaceMesh.Get() && Combined != Fixture.BodyMesh.Get());

				// LOD0 pairing is body LOD0 + face LOD1, appended without welding, so the mesh-description
				// vertex counts must sum exactly.
				if (Combined->HasMeshDescription(0))
				{
					const int32 ExpectedVerts =
						Fixture.BodyMesh->GetMeshDescription(0)->Vertices().Num() +
						Fixture.FaceMesh->GetMeshDescription(1)->Vertices().Num();
					TestEqual(TEXT("Combined LOD0 vertex count is the exact sum of body LOD0 + face LOD1"),
						Combined->GetMeshDescription(0)->Vertices().Num(), ExpectedVerts);
				}
				else
				{
					AddWarning(TEXT("The combined mesh has no LOD0 mesh description to count against."));
				}

				// Measurement user-data attachment is the callers' job. The merge itself must not touch its
				// inputs in any observable way.
				TestTrue(TEXT("The face input is byte-untouched"),
					SkelMeshToolTest::CompareVertices(FaceBefore, SkelMeshToolTest::ReadLodModelVertices(Fixture.FaceMesh.Get(), 0), UntouchedTolerance));
				TestTrue(TEXT("The body input is byte-untouched"),
					SkelMeshToolTest::CompareVertices(BodyBefore, SkelMeshToolTest::ReadLodModelVertices(Fixture.BodyMesh.Get(), 0), UntouchedTolerance));

				// Release and collect so repeated runs do not accumulate /Temp asset packages.
				CombinedOwner.Reset();
				CollectGarbage(RF_NoFlags);
			});
		});

		Describe("Data extract for conforming", [this]()
		{
			It("Skeletal template yields the requested parts with model-sized vertex sets", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(true, false);
				if (!Fixture.HasFace())
				{
					AddError(TEXT("Failed to build the working face fixture"));
					return;
				}

				// The archetype face mesh is its own valid conforming template (the round-trip callers do
				// exactly this when re-importing an exported mesh).
				UMetaHumanSkeletalMeshEditTool::FConformTemplateMeshes TemplateMeshes{ Fixture.FaceMesh.Get() };
				UMetaHumanSkeletalMeshEditTool::FImportFromTemplateParams ImportParams;   // eyes + teeth on by default

				TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> Vertices;
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Skeletal template extraction"),
					MeshOps::GetDataForConforming(*SharedModels, TemplateMeshes, ImportParams, Vertices),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success);

				if (const TArray<FVector3f>* HeadVertices = Vertices.Find(EHeadFitToTargetMeshes::Head))
				{
					TestEqual(TEXT("Head vertex count matches the identity model's LOD0 head"),
						HeadVertices->Num(), StateOps::GetNumFaceLOD0MeshVertices(*SharedModels, EHeadFitToTargetMeshes::Head));
				}
				else
				{
					AddError(TEXT("Extraction succeeded without a Head entry"));
				}
				TestTrue(TEXT("Left eye extracted"), Vertices.Contains(EHeadFitToTargetMeshes::LeftEye));
				TestTrue(TEXT("Right eye extracted"), Vertices.Contains(EHeadFitToTargetMeshes::RightEye));
				TestTrue(TEXT("Teeth extracted"), Vertices.Contains(EHeadFitToTargetMeshes::Teeth));

				// The part flags gate the outputs (the import UI drives these): head only when both are off.
				ImportParams.bUseEyeMeshes = false;
				ImportParams.bUseTeethMesh = false;
				TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> HeadOnly;
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Head-only extraction"),
					MeshOps::GetDataForConforming(*SharedModels, TemplateMeshes, ImportParams, HeadOnly),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success);
				TestEqual(TEXT("Only the head is extracted when eyes and teeth are disabled"), HeadOnly.Num(), 1);
				TestTrue(TEXT("And that one entry is the head"), HeadOnly.Contains(EHeadFitToTargetMeshes::Head));
			});

			It("A template that is neither skeletal nor static fails cleanly with empty outs", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				// Plain UObject and UDataAsset are both marked abstract in this engine build and cannot be
				// constructed directly, so UPhysicsAsset (already used elsewhere in this file) stands in for
				// a concrete, non-mesh UObject.
				UObject* NotAMesh = NewObject<UPhysicsAsset>(GetTransientPackage());
				UMetaHumanSkeletalMeshEditTool::FConformTemplateMeshes TemplateMeshes{ NotAMesh };
				UMetaHumanSkeletalMeshEditTool::FImportFromTemplateParams ImportParams;

				AddExpectedError(TEXT("Template Mesh is invalid"), EAutomationExpectedErrorFlags::Contains, 1);

				TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> Vertices;
				// Pre-seed to prove the out-param hygiene: failure must leave it empty, not merely unchanged.
				Vertices.Add(EHeadFitToTargetMeshes::Head, { FVector3f::ZeroVector });

				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Invalid template"),
					MeshOps::GetDataForConforming(*SharedModels, TemplateMeshes, ImportParams, Vertices),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::InvalidInputData);
				TestEqual(TEXT("Out map is empty on failure"), Vertices.Num(), 0);
			});

			It("Body joints extract against a body mesh with joint-count-sized arrays", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(false, true);
				if (!Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working body fixture"));
					return;
				}

				TArray<FVector3f> Translations;
				TArray<FVector3f> Rotations;
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Joint extraction from the body mesh"),
					MeshOps::GetJointsForBodyConformingFromMesh(*SharedModels, Fixture.BodyMesh.Get(), Translations, Rotations),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success);

				const int32 JointCount = SharedModels->BodyArchetypeDna->GetJointCount();
				TestEqual(TEXT("Translation count matches the body archetype DNA joint count"), Translations.Num(), JointCount);

				// Both arrays are joint-count sized: sizing the rotations by bone count would hand the
				// caller an uninitialized tail past the joint count.
				TestEqual(TEXT("Rotation count matches the translation count (joint-count sizing)"), Rotations.Num(), Translations.Num());
			});

			It("Joint extraction from a face mesh reports InvalidInputBones", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(true, false);
				if (!Fixture.HasFace())
				{
					AddError(TEXT("Failed to build the working face fixture"));
					return;
				}

				AddExpectedError(TEXT("must be consistent with MetaHuman topology"), EAutomationExpectedErrorFlags::Contains, 1);

				TArray<FVector3f> Translations;
				TArray<FVector3f> Rotations;
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Joint extraction from a face mesh"),
					MeshOps::GetJointsForBodyConformingFromMesh(*SharedModels, Fixture.FaceMesh.Get(), Translations, Rotations),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::InvalidInputBones);

				// This path honors the same "empty on every non-Success return" contract as the DNA-based
				TestTrue(TEXT("Both out-arrays are empty on the non-Success return"), Translations.IsEmpty() && Rotations.IsEmpty());
			});

			It("Null inputs report GeneralError with the documented logs", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				// Both null-input guards log a "... not provided." error. The pattern is registered once for
				// both hits (registering the same pattern twice is itself an automation error).
				AddExpectedError(TEXT("not provided"), EAutomationExpectedErrorFlags::Contains, 2);

				{
					TArray<FVector3f> Translations;
					TArray<FVector3f> Rotations;
					SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Joint extraction from a null mesh"),
						MeshOps::GetJointsForBodyConformingFromMesh(*SharedModels, nullptr, Translations, Rotations),
						UMetaHumanSkeletalMeshEditTool::EImportErrorCode::GeneralError);
					TestTrue(TEXT("Outs are empty for the null-mesh guard"), Translations.IsEmpty() && Rotations.IsEmpty());
				}

				{
					TArray<FVector3f> Vertices;
					SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Body-mesh extraction with a null body template"),
						MeshOps::GetMeshForBodyConformingFromMeshes(*SharedModels, nullptr, nullptr, /*bMatchVerticesByUVs*/ false, Vertices),
						UMetaHumanSkeletalMeshEditTool::EImportErrorCode::GeneralError);
					TestTrue(TEXT("Out vertices are empty for the null-template guard"), Vertices.IsEmpty());
				}
			});

			It("Body+head meshes combine into the combined-DNA vertex layout", [this]()
			{
				if (!SharedModels || !PristineMeshes)
				{
					return;
				}

				if (!SharedModels->CombinedArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared models carry no combined archetype DNA"));
					return;
				}

				FFixture Fixture = SkelMeshToolTest::MakeWorkingMeshes(true, true);
				if (!Fixture.HasFace() || !Fixture.HasBody())
				{
					AddError(TEXT("Failed to build the working mesh fixture"));
					return;
				}

				TArray<FVector3f> Vertices;
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Body+head extraction"),
					MeshOps::GetMeshForBodyConformingFromMeshes(*SharedModels, Fixture.BodyMesh.Get(), Fixture.FaceMesh.Get(), /*bMatchVerticesByUVs*/ false, Vertices),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success);

				// The head verts are remapped into the combined layout via GetBodyToCombinedMapping, so the
				// final array must be sized to the body model's own combined LOD0 count. That is the same
				// source the mapping and the DNA-based sibling extraction use, and it is not guaranteed to
				// agree with the combined archetype DNA reader's own raw vertex count.
				TestEqual(TEXT("Output is sized to the combined LOD0 vertex count"),
					Vertices.Num(), StateOps::GetNumBodyLOD0MeshVertices(*SharedModels, /*bInCombined*/ true));

				// Size alone cannot catch a misplaced scatter. Extract the body alone (null head template) and
				// verify every mapped index of the combined output carries exactly that body vertex. This is
				// the same per-index oracle the StateOps suite uses for the DNA variant.
				TArray<FVector3f> BodyOnly;
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Body-only extraction (scatter oracle)"),
					MeshOps::GetMeshForBodyConformingFromMeshes(*SharedModels, Fixture.BodyMesh.Get(), nullptr, /*bMatchVerticesByUVs*/ false, BodyOnly),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success);

				const TArray<int32> Mapping = StateOps::GetBodyToCombinedMapping(*SharedModels);
				if (TestEqual(TEXT("The body-to-combined mapping is body-count sized"), Mapping.Num(), BodyOnly.Num()))
				{
					// Exact equality on purpose: the scatter is a verbatim copy of the same deterministic
					// reads, so any difference is a wrong index, not float noise. First mismatch reported
					// for diagnosability.
					int32 FirstMismatch = INDEX_NONE;
					for (int32 VertexIndex = 0; VertexIndex < Mapping.Num(); ++VertexIndex)
					{
						if (!Vertices.IsValidIndex(Mapping[VertexIndex]) || Vertices[Mapping[VertexIndex]] != BodyOnly[VertexIndex])
						{
							FirstMismatch = VertexIndex;
							break;
						}
					}
					TestTrue(FString::Printf(TEXT("Every mapped combined index carries exactly its body vertex (first mismatch: %d)"), FirstMismatch),
						FirstMismatch == INDEX_NONE);
				}
			});
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
