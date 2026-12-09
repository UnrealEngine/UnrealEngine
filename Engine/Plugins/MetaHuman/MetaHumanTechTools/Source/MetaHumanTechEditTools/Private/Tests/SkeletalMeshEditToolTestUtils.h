// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Memory/SharedBuffer.h"
#include "MetaHumanSkeletalMeshEditTool.h"
#include "Misc/NotNull.h"
#include "UObject/StrongObjectPtr.h"

class FAutomationTestBase;
class IDNAReader;
class UMetaHumanSkeletalMeshEditToolConfig;
class USkeletalMesh;

// Test fixtures for the UMetaHumanSkeletalMeshEditTool / StateOps automation specs.
//
// Identity models can only be built from MetaHuman content on disk. A usable state must come from
// FMetaHumanCharacterIdentity::CreateState(); the accessors of any other state assert. Each model
// path is checked before the build runs, because the construction tier asserts on a missing
// archetype DNA.
//
// Gating policy for all three suites: the MetaHuman content is required. Each suite's data-driven
// wrapper has a BeforeEach that reports an AddError when the shared models are unavailable. The
// mesh-driven suites also check the pristine meshes. Every data-driven row then fails loudly on an
// unsynced machine instead of skipping silently.
namespace UE::MetaHuman::SkelMeshToolTest
{
	/**
	 * Resolves the MetaHumanCharacter plugin content directory through IPluginManager at runtime,
	 * without linking against the MetaHumanCharacter module. Returns empty if the plugin is absent.
	 */
	FString GetMetaHumanCharacterContentDir();

	/**
	 * Fills OutParams with the same values MetaHumanCharacter's asset generator uses for the MetaHuman
	 * template, resolved at runtime. Returns false unless every resolved model path and DNA file
	 * exists on disk. On failure, OutParams is not usable.
	 */
	bool ResolveIdentityModelInitParams(UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams& OutParams);

	/**
	 * Face and body identity models, built once per process. Model initialization loads the PCA data
	 * and takes seconds, not milliseconds. Returns nullptr when the test data is absent. Every test
	 * shares the returned models and must never modify them.
	 *
	 * Every field is validated before the models are published, including the archetype DNA readers.
	 * A half-populated FIdentityModels would let the rows that need an archetype reader (a third of
	 * the suite) skip silently while the gate still reported the test data as available.
	 */
	const UMetaHumanSkeletalMeshEditTool::FIdentityModels* GetSharedIdentityModels();

	/** Fresh archetype states off the shared models. Null when the test data is absent. */
	TSharedPtr<FMetaHumanCharacterIdentity::FState> MakeArchetypeFaceState();
	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> MakeArchetypeBodyState();

	/**
	 * MakeArchetype*State plus failure reporting. A null result was already reported through InTest as
	 * an error, so a row can reduce its fixture setup to a single early-return null check.
	 */
	TSharedPtr<FMetaHumanCharacterIdentity::FState> RequireArchetypeFaceState(FAutomationTestBase& InTest);
	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> RequireArchetypeBodyState(FAutomationTestBase& InTest);

	/** Standard capability skip: reports "SKIPPED: <reason>." through InTest as info. */
	void SkipRow(FAutomationTestBase& InTest, const FString& InReason);

	/**
	 * A copy of InBaseState reshaped through its first body constraint, for tests that need a body
	 * that differs from the archetype. Returns null when the model exposes no constraints.
	 *
	 * The difference is driven through a measurement constraint on purpose. A preset that differs only
	 * in a field the operation under test ignores makes that test vacuous; a region blend ignores the
	 * global delta scale, for instance. Reshaping cannot report failure, so callers must still assert
	 * that the result differs from the base before drawing any conclusion from it.
	 */
	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> MakeReshapedBodyState(const FMetaHumanCharacterBodyIdentity::FState& InBaseState);

	/**
	 * MakeReshapedBodyState plus the caller obligations it documents. Reports a standard skip when the
	 * model exposes no constraints, and asserts that the preset differs from the base before returning
	 * it. A null result is either an already-reported skip or an already-failed premise, so a row can
	 * early-return on it without further reporting.
	 */
	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> RequireDistinctPreset(FAutomationTestBase& InTest, const FMetaHumanCharacterBodyIdentity::FState& InBaseState);

	/**
	 * Builds the serializable state that hydration consumes. It carries the archetype's own settings,
	 * so hydrating it is an identity transform. That is what makes a byte round-trip assertion
	 * meaningful.
	 */
	bool MakeArchetypeEditState(UMetaHumanSkeletalMeshEditTool::FEditState& OutState);

	// Serialize-and-compare: the primary state assertion primitive.
	FSharedBuffer SerializeFaceState(const FMetaHumanCharacterIdentity::FState& InState);
	FSharedBuffer SerializeBodyState(const FMetaHumanCharacterBodyIdentity::FState& InState);

	/**
	 * True when both buffers hold the same bytes. An empty buffer is never equal to anything, not even
	 * another empty buffer. The serialize helpers return an empty buffer when serialization failed, so
	 * treating two of them as equal would let a double failure satisfy every "the state is unchanged"
	 * assertion in the suite.
	 */
	bool AreBuffersEqual(const FSharedBuffer& InLhs, const FSharedBuffer& InRhs);

	/**
	 * True when both buffers are usable and their bytes differ. Use this when a test must prove that a
	 * state changed. !AreBuffersEqual() is satisfied by an empty buffer, so it cannot tell an edit
	 * apart from a serialization that produced nothing.
	 */
	bool BuffersDiffer(const FSharedBuffer& InLhs, const FSharedBuffer& InRhs);

	/** Size + checksum, for failure messages (the buffers themselves are opaque). */
	FString DescribeBuffer(const FSharedBuffer& InBuffer);

	/**
	 * Asserts that two import error codes match, reporting both by name.
	 * Comparing them as integers makes a failure read "expected 3, got 1", which is only legible with
	 * the header open. The enumerator order is also not obvious: Success is the last value, not the first.
	 */
	void TestImportErrorCode(FAutomationTestBase& InTest, const FString& InWhat, UMetaHumanSkeletalMeshEditTool::EImportErrorCode InActual, UMetaHumanSkeletalMeshEditTool::EImportErrorCode InExpected);

	/**
	 * True when both arrays are the same length and no component deviates by more than InTolerance.
	 * A length mismatch reports the largest representable delta, so a caller that compares OutMaxDelta
	 * against a tolerance of its own cannot read a mis-sized array as a perfect match.
	 * EMPTY arrays are refused as a match for the same reason: two empty reads are a double read
	 * failure, not sameness (same policy as AreBuffersEqual and RefPosesMatch).
	 */
	bool CompareVertices(TConstArrayView<FVector3f> InLhs, TConstArrayView<FVector3f> InRhs, float InTolerance, float& OutMaxDelta);

	/** As above, for callers that do not report the delta. */
	bool CompareVertices(TConstArrayView<FVector3f> InLhs, TConstArrayView<FVector3f> InRhs, float InTolerance);

	/**
	 * True when both arrays are the same length and at least one component deviates by more than
	 * InTolerance. Use this when a test must prove that something changed.
	 *
	 * A length mismatch returns false. That is the reason this exists alongside CompareVertices:
	 * !CompareVertices() is satisfied by a mis-sized or empty array, so it cannot distinguish a real
	 * edit from an evaluation that returned nothing.
	 */
	bool VerticesDiffer(TConstArrayView<FVector3f> InLhs, TConstArrayView<FVector3f> InRhs, float InTolerance, float& OutMaxDelta);

	/** As above, for callers that do not report the delta. */
	bool VerticesDiffer(TConstArrayView<FVector3f> InLhs, TConstArrayView<FVector3f> InRhs, float InTolerance);

	/**
	 * LOD0 vertex positions from a DNA reader, packed for CompareVertices/VerticesDiffer. Empty for
	 * a null reader. Reads the whole LOD rather than a sample, because comparing a prefix cannot tell
	 * a DNA write that landed outside the sampled range from one that never happened.
	 */
	TArray<FVector3f> ReadDnaLod0Vertices(const TSharedPtr<IDNAReader>& InReader);

	/** The six +/-X, +/-Y, +/-Z directions, for tests that cast rays through a known vertex from every side. */
	TConstArrayView<FVector> GetCardinalAxes();

	/**
	 * The first InCount vertices of one DNA part mesh, converted through FState::GetVertex into the same
	 * space the evaluated vertices use. InEvaluated is the state's own Evaluate().Vertices array.
	 */
	TArray<FVector3f> HarvestFacePartVertices(const FMetaHumanCharacterIdentity::FState& InState, const TArray<FVector3f>& InEvaluated, int32 InDnaMeshIndex, int32 InCount);

	/** As above for the body state's part meshes. */
	TArray<FVector3f> HarvestBodyPartVertices(const FMetaHumanCharacterBodyIdentity::FState& InState, const TArray<FVector3f>& InEvaluated, int32 InDnaMeshIndex, int32 InCount);

	/**
	 * The head parts the shared fixtures' MetaHuman content carries. A part outside this set belongs
	 * inline at its point of use.
	 */
	static const FName HeadPartName(TEXT("Head"));
	static const FName TeethPartName(TEXT("Teeth"));
	static const FName LeftEyePartName(TEXT("LeftEye"));
	static const FName RightEyePartName(TEXT("RightEye"));

	/**
	 * DNA part-mesh indices for the standard MetaHuman layout (Head 0, Teeth 1, LeftEye 3, RightEye 4),
	 * keyed by part name. Matches what the shared identity models are built with.
	 */
	const TMap<FName, int32>& GetHeadPartDnaMeshIndices();

	// ------------------------------------------------------------------------
	// MeshOps mesh fixtures (MetaHumanSkeletalMeshEditToolMeshOps.spec.cpp).
	// MeshOps operates on real skeletal meshes with DNA user data plus an FDNAToSkelMeshMap, so these
	// fixtures are far heavier than the state fixtures above. The pristine pair is built once per
	// process through the DNA interchange import, which takes seconds. Every mesh-writing row works
	// on a DuplicateObject copy.
	// ------------------------------------------------------------------------

	/**
	 * Fills OutParams with the creation inputs the asset generator uses for the MetaHuman
	 * template (bCreateMeshFromDNA / bBuildArchetypeMeshesFromDna, skeletons resolved through
	 * FMetaHumanCommonDataUtils). The values are transcribed here so the fixture needs no build
	 * dependency on that plugin. Returns false unless the identity models are available and both
	 * skeleton assets load. On failure, OutParams is not usable.
	 */
	bool ResolveCreationParams(UMetaHumanSkeletalMeshEditTool::FCreationParams& OutParams);

	/**
	 * Face and body archetype meshes built once per process from the archetype DNA, through the same
	 * construction path Initialize takes for the MetaHuman template. They are rooted for the process
	 * lifetime and never modified; rows duplicate them via MakeWorkingMeshes(). Null when the content
	 * is unavailable or the interchange import failed. Both meshes are validated before being
	 * published: DNA user data present, LOD model present, DNA map constructible. The reason is the
	 * same one GetSharedIdentityModels() validates every field for: a half-usable fixture makes rows
	 * skip silently behind a green gate.
	 */
	struct FPristineMeshes
	{
		TStrongObjectPtr<USkeletalMesh> FaceMesh;
		TStrongObjectPtr<USkeletalMesh> BodyMesh;
	};
	const FPristineMeshes* GetSharedPristineMeshes();

	/**
	 * Transient PARAMETRIC identity config built from the same resolved MetaHuman content the other fixtures
	 * use, so rows can drive the REAL Initialize path without authored config content. The loose .dna files
	 * from ResolveIdentityModelInitParams are wrapped in transient UDNA objects via UDNA::Init(Filename).
	 * Rooted for the process lifetime. Null when the content is unavailable or any input fails to build.
	 */
	const UMetaHumanSkeletalMeshEditToolConfig* GetSharedTestIdentityConfig();

	/**
	 * As above, but BodyMode = FixedMeshSet with a single BodyMeshSet entry: Mesh = an isolated duplicate
	 * of the pristine body archetype mesh, CombinedMesh = a transient combined body+head mesh built the
	 * same way the MeshOps neck-adapt fixture builds one. For rows that need a prebuilt
	 * (state-independent) body.
	 */
	const UMetaHumanSkeletalMeshEditToolConfig* GetSharedFixedBodyTestIdentityConfig();

	/**
	 * Caller-owned working copies of the pristine meshes plus fresh DNA maps, mirroring what
	 * Initialize returns in FCreatedMeshes. The meshes live in the transient package and are kept
	 * alive only by the strong pointers here. Release() or destruction unroots them for GC.
	 */
	struct FWorkingMeshFixture
	{
		TStrongObjectPtr<USkeletalMesh> FaceMesh;
		TStrongObjectPtr<USkeletalMesh> BodyMesh;
		TSharedPtr<FDNAToSkelMeshMap> FaceDnaMap;
		TSharedPtr<FDNAToSkelMeshMap> BodyDnaMap;

		bool HasFace() const { return FaceMesh.IsValid() && FaceDnaMap.IsValid(); }
		bool HasBody() const { return BodyMesh.IsValid() && BodyDnaMap.IsValid(); }

		void Release()
		{
			FaceDnaMap.Reset();
			BodyDnaMap.Reset();
			FaceMesh.Reset();
			BodyMesh.Reset();
		}
	};

	/**
	 * Duplicates the requested pristine meshes into the transient package and builds fresh DNA maps.
	 * Only the requested halves are populated, because duplicating an unused ~100MB mesh per row is
	 * pure waste. A fixture whose requested half failed to build reports !HasFace()/!HasBody(); it is
	 * never half-usable.
	 */
	FWorkingMeshFixture MakeWorkingMeshes(bool bInFace, bool bInBody);

	// Observation channels. MeshOps returns void or bool almost everywhere, so every assertion in
	// the MeshOps suite reads a detectable side effect instead of trusting an op's self-report.

	/**
	 * LOD-model vertex positions (FSoftSkinVertex::Position across all sections, in section order).
	 * This is the channel UpdateLODModelVertexPositions writes. Empty for a null mesh or missing LOD,
	 * which CompareVertices/VerticesDiffer already refuse to read as a match.
	 */
	TArray<FVector3f> ReadLodModelVertices(USkeletalMesh* InMesh, int32 InLodIndex);

	/**
	 * Vertex positions from the mesh's mesh description at the given LOD. This is the channel the
	 * merged-preview mirror and UpdateMeshDescriptionFromLODModel write. Empty for a null mesh or
	 * missing description, which CompareVertices/VerticesDiffer already refuse to read as a match.
	 */
	TArray<FVector3f> ReadMeshDescriptionVertices(USkeletalMesh* InMesh, int32 InLodIndex);

	/** Raw ref-skeleton bone pose: the channel that joint updates and the neutral-joint revert write. */
	TArray<FTransform> SnapshotRefPose(const USkeletalMesh* InMesh);

	/** True when both poses have the same bone count and every transform matches within InTolerance. */
	bool RefPosesMatch(const TArray<FTransform>& InLhs, const TArray<FTransform>& InRhs, float InTolerance);

	/** LOD0 vertices of the DNA user data on the mesh: the channel EUpdateFlags::DNA writes. */
	TArray<FVector3f> ReadMeshDnaVertices(USkeletalMesh* InMesh);

	/**
	 * Subscribes to the tool's five delegates and records their invocation order, for the
	 * delegate-contract rows in MetaHumanSkeletalMeshEditTool.spec.cpp (pending; the recorder is
	 * unused until that spec lands). RAII: the destructor unbinds from the observed tool when the
	 * tool is still alive. The bindings capture this recorder's address, so they can never outlive it.
	 */
	class FDelegateRecorder
	{
	public:
		enum class EEvent : uint8
		{
			FaceStateChanged,
			BodyStateChanged,
			FaceMeshUpdated,
			BodyMeshUpdated,
			Committed
		};

		FDelegateRecorder() = default;
		~FDelegateRecorder();

		// The bindings capture this object's address, so it must not be copied or moved while observing.
		FDelegateRecorder(const FDelegateRecorder&) = delete;
		FDelegateRecorder& operator=(const FDelegateRecorder&) = delete;

		/**
		 * Binds to the tool's delegates. Existing bindings on the tool (from other parties) are left intact.
		 * Re-observing first unbinds this recorder's previous bindings, so they can never be orphaned.
		 */
		void Observe(TNotNull<UMetaHumanSkeletalMeshEditTool*> InTool);

		/** Removes this recorder's bindings. The destructor calls this for the observed tool. */
		void StopObserving(TNotNull<UMetaHumanSkeletalMeshEditTool*> InTool);

		void Reset() { Events.Reset(); }
		const TArray<EEvent>& GetEvents() const { return Events; }
		int32 CountOf(EEvent InEvent) const;

	private:
		TArray<EEvent> Events;
		TWeakObjectPtr<UMetaHumanSkeletalMeshEditTool> ObservedTool;
		FDelegateHandle FaceStateHandle;
		FDelegateHandle BodyStateHandle;
		FDelegateHandle FaceMeshHandle;
		FDelegateHandle BodyMeshHandle;
		FDelegateHandle CommittedHandle;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
