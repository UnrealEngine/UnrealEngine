// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MetaHumanSkeletalMeshEditTool.h"
#include "SkeletalMeshTool/SkeletalMeshToolInternal.h"
#include "SkeletalMeshEditToolTestUtils.h"


BEGIN_DEFINE_SPEC(FMetaHumanSkeletalMeshEditToolStateOpsSpec,
	"MetaHuman.TechTools.SkeletalMeshEditToolStateOps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

	// Set by the data-driven wrapper's BeforeEach. Null means the required MetaHuman content is not
	// synced, which that BeforeEach has already reported as an error. Rows early-return on null.
	const UMetaHumanSkeletalMeshEditTool::FIdentityModels* SharedModels = nullptr;

	// SetTeethVariant's option table needs 15 named options plus 8 teeth characters. The count lives
	// here so a table that grows cannot leave a row silently skipping.
	static constexpr int32 RequiredTeethVariantCount = 15 + 8;

END_DEFINE_SPEC(FMetaHumanSkeletalMeshEditToolStateOpsSpec)

void FMetaHumanSkeletalMeshEditToolStateOpsSpec::Define()
{
	using namespace UE::MetaHuman;

	using FFaceState = FMetaHumanCharacterIdentity::FState;
	using FBodyState = FMetaHumanCharacterBodyIdentity::FState;

	// Validate the fixture and test data. Runs with or without content and reports availability rather than failing,
	// so the availability signal itself is visible on every machine. The data-driven sections below
	// treat missing content as an error instead (see the wrapper's BeforeEach).
	Describe("Fixture and data validation", [this]()
	{
		It("Resolve identity-model init params", [this]()
		{
			UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams Params;
			if (SkelMeshToolTest::ResolveIdentityModelInitParams(Params))
			{
				TestFalse(TEXT("Face model path"), Params.FaceModelPath.IsEmpty());
				TestFalse(TEXT("Body model path"), Params.BodyModelPath.IsEmpty());
				TestFalse(TEXT("Legacy bodies path"), Params.LegacyBodiesPath.IsEmpty());
				TestFalse(TEXT("Combined body DNA path"), Params.CombinedBodyDnaPath.IsEmpty());
				TestFalse(TEXT("Face archetype DNA path"), Params.FaceArchetypeDnaPath.IsEmpty());
				TestFalse(TEXT("Body archetype DNA path"), Params.BodyArchetypeDnaPath.IsEmpty());
				TestEqual(TEXT("Head orientation is Y_UP"), static_cast<int32>(Params.HeadOrientation), static_cast<int32>(EMetaHumanCharacterOrientation::Y_UP));
			}
			else
			{
				AddInfo(FString::Printf(TEXT("MetaHuman model data not resolvable (content dir: '%s'). Data-driven rows will fail with an error."),
					*SkelMeshToolTest::GetMetaHumanCharacterContentDir()));

				// Resolution refuses to hand out unvalidated paths, so the model build must also be unavailable.
				TestNull(TEXT("Identity models must be unavailable when path resolution fails"), (const void*)SkelMeshToolTest::GetSharedIdentityModels());
			}
		});

		It("Build identity models", [this]()
		{
			UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams Params;
			if (!SkelMeshToolTest::ResolveIdentityModelInitParams(Params))
			{
				SkelMeshToolTest::SkipRow(*this, TEXT("MetaHuman model data is not synced in this workspace"));
				return;
			}

			const UMetaHumanSkeletalMeshEditTool::FIdentityModels* Models = SkelMeshToolTest::GetSharedIdentityModels();
			TestNotNull(TEXT("Identity models built from present data"), (const void*)Models);
			if (!Models)
			{
				return;
			}

			TestTrue(TEXT("Face identity model"), Models->Face.IsValid());
			TestTrue(TEXT("Body identity model"), Models->Body.IsValid());
			TestTrue(TEXT("Face archetype DNA reader"), Models->FaceArchetypeDna.IsValid());
			TestTrue(TEXT("Body archetype DNA reader"), Models->BodyArchetypeDna.IsValid());
			TestTrue(TEXT("Combined archetype DNA reader"), Models->CombinedArchetypeDna.IsValid());
		});

		It("Return no body DNA when no base reader is supplied", [this]()
		{
			const FBodyState BodyState;
			TestFalse(TEXT("BodyStateToDna without a base reader"), StateOps::BodyStateToDna(BodyState, nullptr).IsValid());
		});

		It("Reject a null face DNA before touching models or states", [this]()
		{
			const UMetaHumanSkeletalMeshEditTool::FIdentityModels EmptyModels;
			const FFaceState FaceState;
			const FBodyState BodyState;

			// The guard order is the assertion. Reaching the models or states here, rather than the
			// face-DNA check first, would assert instead of returning null.
			TestFalse(TEXT("AlignFaceDnaWithBody without face DNA"),
				StateOps::AlignFaceDnaWithBody(EmptyModels, nullptr, BodyState, FaceState, nullptr, nullptr, /*bInUpdateDescendentFaceJoints*/ false).IsValid());
		});

		It("Do not merge face DNA when a reader is invalid", [this]()
		{
			AddExpectedError(TEXT("Cannot merge face DNA"), EAutomationExpectedErrorFlags::Contains, 1);

			const UMetaHumanSkeletalMeshEditTool::FIdentityModels EmptyModels;
			const FFaceState FaceState;
			const FBodyState BodyState;

			TestFalse(TEXT("BuildMergedFaceDna with invalid readers"),
				StateOps::BuildMergedFaceDna(EmptyModels, BodyState, FaceState, nullptr, nullptr, /*bInUpdateDescendentFaceJoints*/ false).IsValid());
		});
	});

	// The BeforeEach below is the single availability gate. The MetaHuman content is required for
	// these rows, so a missing model set is reported as an error (a loud failure).
	Describe("StateOps", [this]()
	{
		BeforeEach([this]()
		{
			SharedModels = SkelMeshToolTest::GetSharedIdentityModels();
			if (!SharedModels)
			{
				AddError(TEXT("MetaHuman identity model data is not available in this workspace. Sync the required MetaHuman content before running this suite."));
			}
		});

		AfterEach([this]()
		{
			SharedModels = nullptr;
		});

		Describe("State hydrate", [this]()
		{
			It("Initialize usable face and body states from serialized archetype data", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				UMetaHumanSkeletalMeshEditTool::FEditState EditState;
				if (!SkelMeshToolTest::MakeArchetypeEditState(EditState))
				{
					AddError(TEXT("Failed to build the archetype edit state"));
					return;
				}

				TSharedPtr<FFaceState> FaceState;
				TSharedPtr<FBodyState> BodyState;
				TestTrue(TEXT("HydrateStates succeeded"), StateOps::HydrateStates(EditState, *SharedModels, FaceState, BodyState));

				TestTrue(TEXT("Face state valid"), FaceState.IsValid());
				TestTrue(TEXT("Body state valid"), BodyState.IsValid());
				if (FaceState.IsValid())
				{
					TestTrue(TEXT("Face state evaluates to vertices"), FaceState->Evaluate().Vertices.Num() > 0);
				}
				if (BodyState.IsValid())
				{
					TestTrue(TEXT("Body state evaluates to vertices"), BodyState->GetVerticesAndVertexNormals().Vertices.Num() > 0);
				}
			});

			It("Round-trip the state buffers byte-for-byte", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				// Hydrating the archetype's own settings is an identity transform, so re-serializing must
				// reproduce the input bytes exactly.
				UMetaHumanSkeletalMeshEditTool::FEditState EditState;
				if (!SkelMeshToolTest::MakeArchetypeEditState(EditState))
				{
					AddError(TEXT("Failed to build the archetype edit state"));
					return;
				}

				TSharedPtr<FFaceState> FaceState;
				TSharedPtr<FBodyState> BodyState;
				if (!StateOps::HydrateStates(EditState, *SharedModels, FaceState, BodyState))
				{
					AddError(TEXT("HydrateStates failed on archetype data"));
					return;
				}

				const FSharedBuffer FaceRoundTrip = SkelMeshToolTest::SerializeFaceState(*FaceState);
				const FSharedBuffer BodyRoundTrip = SkelMeshToolTest::SerializeBodyState(*BodyState);

				TestTrue(FString::Printf(TEXT("Face state round-trip (in: %s, out: %s)"),
					*SkelMeshToolTest::DescribeBuffer(EditState.FaceStateData), *SkelMeshToolTest::DescribeBuffer(FaceRoundTrip)),
					SkelMeshToolTest::AreBuffersEqual(EditState.FaceStateData, FaceRoundTrip));

				TestTrue(FString::Printf(TEXT("Body state round-trip (in: %s, out: %s)"),
					*SkelMeshToolTest::DescribeBuffer(EditState.BodyStateData), *SkelMeshToolTest::DescribeBuffer(BodyRoundTrip)),
					SkelMeshToolTest::AreBuffersEqual(EditState.BodyStateData, BodyRoundTrip));
			});

			It("Read the vertex delta scale from the serialized state and the other settings from the input", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				const UMetaHumanSkeletalMeshEditTool::FIdentityModels& Models = *SharedModels;

				// Pins the current split of FEditState::FaceEvaluationSettings. Hydration seeds the settings,
				// deserializes over them, then applies the head scale and the high-frequency variant. Today
				// the vertex delta scale comes from the serialized state; everything else comes from the
				// input. A serialization-format change can legitimately move a field between columns. If this
				// row starts failing, re-derive the expectations here rather than "fixing" hydration.
				TSharedPtr<FFaceState> SourceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!SourceState.IsValid())
				{
					return;
				}
				if (SourceState->GetNumHighFrequencyVariants() < 3)
				{
					SkelMeshToolTest::SkipRow(*this, TEXT("the face model reports fewer than 3 high-frequency variants, so the variant column cannot be distinguished"));
					return;
				}

				// Every expectation must also differ from the archetype default, or a hydration that ignored
				// both the buffer and the input would satisfy this row.
				const FMetaHumanCharacterIdentity::FSettings DefaultSettings = SourceState->GetSettings();
				const float DefaultVertexDeltaScale = DefaultSettings.GlobalVertexDeltaScale();
				const float DefaultHighFrequencyScale = DefaultSettings.GlobalHighFrequencyScale();
				const float DefaultHeadScale = SourceState->GetFaceScale();
				const int32 DefaultHighFrequencyVariant = SourceState->GetHighFrequencyVariant();

				// Every value below differs from the input, so any field the input fails to control is visible.
				constexpr int32 SourceHighFrequencyVariant = 1;
				{
					FMetaHumanCharacterIdentity::FSettings SourceSettings = SourceState->GetSettings();
					SourceSettings.SetGlobalVertexDeltaScale(0.25f);
					SourceSettings.SetGlobalHighFrequencyScale(0.5f);
					SourceState->SetSettings(SourceSettings);
					SourceState->SetFaceScale(1.2f);
					SourceState->SetHighFrequencyVariant(SourceHighFrequencyVariant);
				}

				UMetaHumanSkeletalMeshEditTool::FEditState EditState;
				if (!SkelMeshToolTest::MakeArchetypeEditState(EditState))
				{
					AddError(TEXT("Failed to build the archetype edit state"));
					return;
				}
				EditState.FaceStateData = SkelMeshToolTest::SerializeFaceState(*SourceState);
				EditState.FaceEvaluationSettings.GlobalDelta = 0.375f;
				EditState.FaceEvaluationSettings.HighFrequencyDelta = 0.625f;
				EditState.FaceEvaluationSettings.HeadScale = 1.125f;
				EditState.FaceTextureIndex = 2;

				AddInfo(FString::Printf(TEXT("Archetype defaults: vertex delta scale %f, high frequency scale %f, head scale %f, variant %i."),
					DefaultVertexDeltaScale, DefaultHighFrequencyScale, DefaultHeadScale, DefaultHighFrequencyVariant));
				TestFalse(TEXT("The serialized vertex delta scale equals the archetype default (fixture cannot distinguish the columns)"), FMath::IsNearlyEqual(0.25f, DefaultVertexDeltaScale));
				TestFalse(TEXT("The input high frequency scale equals the archetype default (fixture cannot distinguish the columns)"), FMath::IsNearlyEqual(0.625f, DefaultHighFrequencyScale));
				TestFalse(TEXT("The input head scale equals the archetype default (fixture cannot distinguish the columns)"), FMath::IsNearlyEqual(1.125f, DefaultHeadScale));
				TestFalse(TEXT("The input texture index equals the archetype default (fixture cannot distinguish the columns)"), EditState.FaceTextureIndex == DefaultHighFrequencyVariant);

				TSharedPtr<FFaceState> FaceState;
				TSharedPtr<FBodyState> BodyState;
				if (!StateOps::HydrateStates(EditState, Models, FaceState, BodyState))
				{
					AddError(TEXT("HydrateStates failed on archetype data"));
					return;
				}

				const FMetaHumanCharacterIdentity::FSettings Settings = FaceState->GetSettings();
				TestEqual(TEXT("Vertex delta scale comes from the serialized state"), Settings.GlobalVertexDeltaScale(), 0.25f);
				TestEqual(TEXT("High frequency scale comes from the input"), Settings.GlobalHighFrequencyScale(), 0.625f);
				TestEqual(TEXT("Head scale comes from the input"), FaceState->GetFaceScale(), 1.125f);
				TestEqual(TEXT("High frequency variant comes from the input"), FaceState->GetHighFrequencyVariant(), EditState.FaceTextureIndex);
			});

			It("Force a blendable body to the fallback type, changing evaluation", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				const UMetaHumanSkeletalMeshEditTool::FIdentityModels& Models = *SharedModels;

				UMetaHumanSkeletalMeshEditTool::FEditState EditState;
				if (!SkelMeshToolTest::MakeArchetypeEditState(EditState))
				{
					AddError(TEXT("Failed to build the archetype edit state"));
					return;
				}

				// The fallback type must differ from the type the hydrated state would report anyway.
				// f_med_nrw is 0 and several states report 0, so a distinctive fixed body is used instead.
				const EMetaHumanBodyType FallbackType = EMetaHumanBodyType::m_tal_ovw;

				// Baseline with the fallback unset: the serialized body type survives hydration untouched.
				// This also pins which branch the rest of the row takes (the archetype body is blendable).
				TSharedPtr<FFaceState> BaselineFace;
				TSharedPtr<FBodyState> BaselineBody;
				if (!StateOps::HydrateStates(EditState, Models, BaselineFace, BaselineBody))
				{
					AddError(TEXT("HydrateStates failed"));
					return;
				}
				const EMetaHumanBodyType SerializedBodyType = BaselineBody->GetMetaHumanBodyType();
				AddInfo(FString::Printf(TEXT("Body state type after hydrating with no fallback: %i."), static_cast<int32>(SerializedBodyType)));
				TestTrue(TEXT("A blendable body survives hydration when no fallback is set"), SerializedBodyType == EMetaHumanBodyType::BlendableBody);
				if (SerializedBodyType != EMetaHumanBodyType::BlendableBody)
				{
					return;
				}

				const TArray<FVector3f> BaselineVertices = BaselineBody->GetVerticesAndVertexNormals().Vertices;

				// Setting the body type replaces the state with one of the fixed bodies. A fallback that only
				// rewrote metadata would leave the vertices identical.
				EditState.BlendableBodyFallback = FallbackType;
				TSharedPtr<FFaceState> FallbackFace;
				TSharedPtr<FBodyState> FallbackBody;
				if (!StateOps::HydrateStates(EditState, Models, FallbackFace, FallbackBody))
				{
					AddError(TEXT("HydrateStates failed with a fallback body type"));
					return;
				}

				TestEqual(TEXT("Blendable body forced to the fallback type"), static_cast<int32>(FallbackBody->GetMetaHumanBodyType()), static_cast<int32>(FallbackType));

				float MaxDelta = 0.0f;
				const TArray<FVector3f> FallbackVertices = FallbackBody->GetVerticesAndVertexNormals().Vertices;
				const bool bFallbackChangedTheBody = SkelMeshToolTest::VerticesDiffer(BaselineVertices, FallbackVertices, 0.0f, MaxDelta);
				TestTrue(FString::Printf(TEXT("Fallback changes the evaluated body (max delta %f)"), MaxDelta), bFallbackChangedTheBody);
			});

			It("Non-blendable body is left untouched by the fallback", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				// Control for the fallback row above: the fallback type applies only to a blendable body. The
				// archetype's own buffer is blendable, so a non-blendable one is built explicitly to prove
				// the fallback is conditional.
				UMetaHumanSkeletalMeshEditTool::FEditState EditState;
				if (!SkelMeshToolTest::MakeArchetypeEditState(EditState))
				{
					AddError(TEXT("Failed to build the archetype edit state"));
					return;
				}

				TSharedPtr<FBodyState> FixedSource = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FixedSource.IsValid())
				{
					return;
				}
				constexpr EMetaHumanBodyType FixedType = EMetaHumanBodyType::f_med_nrw;
				const EMetaHumanBodyType FallbackType = EMetaHumanBodyType::m_tal_ovw;
				FixedSource->SetMetaHumanBodyType(FixedType);
				if (FixedSource->GetMetaHumanBodyType() != FixedType)
				{
					AddError(FString::Printf(TEXT("Could not build a non-blendable control state: asked for %i, got %i"), (int32)FixedType, (int32)FixedSource->GetMetaHumanBodyType()));
					return;
				}

				EditState.BodyStateData = SkelMeshToolTest::SerializeBodyState(*FixedSource);
				EditState.BlendableBodyFallback = FallbackType;

				TSharedPtr<FFaceState> HydratedFace;
				TSharedPtr<FBodyState> HydratedBody;
				if (!StateOps::HydrateStates(EditState, *SharedModels, HydratedFace, HydratedBody))
				{
					AddError(TEXT("HydrateStates failed on the non-blendable control state"));
					return;
				}
				AddInfo(FString::Printf(TEXT("Control body state type after hydrating with the fallback set: %i (asked for %i, fallback %i)."),
					(int32)HydratedBody->GetMetaHumanBodyType(), (int32)FixedType, (int32)FallbackType));
				TestTrue(TEXT("A non-blendable body keeps its own type"), HydratedBody->GetMetaHumanBodyType() == FixedType);
				TestFalse(TEXT("A non-blendable body type is changed to the fallback"), HydratedBody->GetMetaHumanBodyType() == FallbackType);
				TestTrue(TEXT("A non-blendable body state is unchanged by the fallback"),
					SkelMeshToolTest::AreBuffersEqual(EditState.BodyStateData, SkelMeshToolTest::SerializeBodyState(*HydratedBody)));
			});

			It("Out-params are untouched when the face state data cannot be deserialized", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				AddExpectedError(TEXT("Failed to deserialize face state data"), EAutomationExpectedErrorFlags::Contains, 1);

				// Collateral decoder errors from the Titan/CoreTechLib decode path. The wording depends on
				// where the stream is rejected, so they are suppressed (negative) rather than counted.
				AddExpectedError(TEXT("stream does not contain a MHC state"), EAutomationExpectedErrorFlags::Contains, -1);
				AddExpectedError(TEXT("failed to deserialize string"), EAutomationExpectedErrorFlags::Contains, -1);

				UMetaHumanSkeletalMeshEditTool::FEditState EditState;
				if (!SkelMeshToolTest::MakeArchetypeEditState(EditState))
				{
					AddError(TEXT("Failed to build the archetype edit state"));
					return;
				}

				// The corrupt payload must not be empty: an empty buffer is the documented first-run case
				// and hydrates the archetype successfully (pinned by its own row below). Only garbage
				// exercises the failure path.
				TArray<uint8> Garbage;
				Garbage.SetNumZeroed(64);
				for (int32 Index = 0; Index < Garbage.Num(); ++Index)
				{
					Garbage[Index] = static_cast<uint8>(Index * 7 + 13);
				}
				EditState.FaceStateData = FSharedBuffer::Clone(Garbage.GetData(), Garbage.Num());

				// Pre-seeded out-params: the transactional contract is that failure leaves the caller's
				// states exactly as they were.
				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::MakeArchetypeFaceState();
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::MakeArchetypeBodyState();
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					AddError(TEXT("Failed to pre-seed the out-params, so 'untouched' cannot be observed"));
					return;
				}

				// Identity and contents: the pointers must still refer to the caller's objects, and those
				// objects must not have been written through.
				const FFaceState* FaceObject = FaceState.Get();
				const FBodyState* BodyObject = BodyState.Get();
				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*FaceState);
				const FSharedBuffer BodyBefore = SkelMeshToolTest::SerializeBodyState(*BodyState);

				TestFalse(TEXT("HydrateStates reports failure"), StateOps::HydrateStates(EditState, *SharedModels, FaceState, BodyState));
				TestTrue(TEXT("Face out-param still points at the caller's state"), FaceState.Get() == FaceObject);
				TestTrue(TEXT("Body out-param still points at the caller's state"), BodyState.Get() == BodyObject);
				TestTrue(TEXT("The caller's face state was not written through"),
					SkelMeshToolTest::AreBuffersEqual(FaceBefore, SkelMeshToolTest::SerializeFaceState(*FaceState)));
				TestTrue(TEXT("The caller's body state was not written through"),
					SkelMeshToolTest::AreBuffersEqual(BodyBefore, SkelMeshToolTest::SerializeBodyState(*BodyState)));
			});

			It("Out-params are untouched when only the body state data is unusable", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				// The decoder's messages depend on where Titan rejects, or fails to reject, the stream. All
				// are optional (negative = suppress) because FBodyState::Deserialize accepting garbage is a
				// documented known gap (see the posed-state row). On that path the decode errors fire but
				// no deserialize failure is reported.
				AddExpectedError(TEXT("Failed to deserialize body state data"), EAutomationExpectedErrorFlags::Contains, -1);
				AddExpectedError(TEXT("stream does not contain a MHC body state"), EAutomationExpectedErrorFlags::Contains, -1);
				AddExpectedError(TEXT("is not supported"), EAutomationExpectedErrorFlags::Contains, -1);
				AddExpectedError(TEXT("failed to find legacy dna body type"), EAutomationExpectedErrorFlags::Contains, -1);

				UMetaHumanSkeletalMeshEditTool::FEditState EditState;
				if (!SkelMeshToolTest::MakeArchetypeEditState(EditState))
				{
					AddError(TEXT("Failed to build the archetype edit state"));
					return;
				}

				TArray<uint8> Garbage;
				Garbage.SetNumZeroed(64);
				for (int32 Index = 0; Index < Garbage.Num(); ++Index)
				{
					Garbage[Index] = static_cast<uint8>(Index * 7 + 13);
				}
				EditState.BodyStateData = FSharedBuffer::Clone(Garbage.GetData(), Garbage.Num());

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::MakeArchetypeFaceState();
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::MakeArchetypeBodyState();
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					AddError(TEXT("Failed to pre-seed the out-params, so 'untouched' cannot be observed"));
					return;
				}

				const FFaceState* FaceObject = FaceState.Get();
				const FBodyState* BodyObject = BodyState.Get();
				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*FaceState);
				const FSharedBuffer BodyBefore = SkelMeshToolTest::SerializeBodyState(*BodyState);

				const bool bHydrated = StateOps::HydrateStates(EditState, *SharedModels, FaceState, BodyState);
				if (bHydrated)
				{
					// Success is only reachable through the known gap: Titan RestoreState accepted a
					// garbage stream, so HydrateStates cannot reject it. This row characterizes the
					// behavior; it does not pin it.
					AddWarning(TEXT("KNOWN GAP: a corrupt body state buffer was accepted. FBodyState::Deserialize (Titan RestoreState) reports success on garbage, so the all-or-nothing failure contract cannot be exercised for the body until CoreTechLib reports decode failures."));

					// Success must still honor the publish contract: the out-params are replaced rather
					// than written through.
					TestTrue(TEXT("Success replaces the face out-param"), FaceState.Get() != FaceObject);
					TestTrue(TEXT("Success replaces the body out-param"), BodyState.Get() != BodyObject);
				}
				else
				{
					// The transactional contract under test: hydration is all-or-nothing, and failure
					// leaves the caller's states exactly as they were despite a successful face deserialize.
					TestTrue(TEXT("Face out-param still points at the caller's state"), FaceState.Get() == FaceObject);
					TestTrue(TEXT("Body out-param still points at the caller's state"), BodyState.Get() == BodyObject);
					TestTrue(TEXT("The caller's face state was not written through (all-or-nothing)"),
						SkelMeshToolTest::AreBuffersEqual(FaceBefore, SkelMeshToolTest::SerializeFaceState(*FaceState)));
					TestTrue(TEXT("The caller's body state was not written through"),
						SkelMeshToolTest::AreBuffersEqual(BodyBefore, SkelMeshToolTest::SerializeBodyState(*BodyState)));
				}
			});

			It("Init the archetype from an empty first-run payload, replacing the out-params", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				UMetaHumanSkeletalMeshEditTool::FEditState EditState;
				if (!SkelMeshToolTest::MakeArchetypeEditState(EditState))
				{
					AddError(TEXT("Failed to build the archetype edit state"));
					return;
				}

				// An empty buffer means first-run data: the character has never committed a state.
				// Hydration keeps the freshly created archetype state and succeeds.
				EditState.FaceStateData = FSharedBuffer();
				EditState.BodyStateData = FSharedBuffer();

				// Pre-seeded so the publish is observable as a replacement rather than a write-through.
				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::MakeArchetypeFaceState();
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::MakeArchetypeBodyState();
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					AddError(TEXT("Failed to pre-seed the out-params, so the replacement cannot be observed"));
					return;
				}
				const FFaceState* FaceObject = FaceState.Get();
				const FBodyState* BodyObject = BodyState.Get();

				TestTrue(TEXT("HydrateStates succeeds on empty first-run payloads"), StateOps::HydrateStates(EditState, *SharedModels, FaceState, BodyState));
				TestTrue(TEXT("Success replaces the face out-param"), FaceState.IsValid() && FaceState.Get() != FaceObject);
				TestTrue(TEXT("Success replaces the body out-param"), BodyState.IsValid() && BodyState.Get() != BodyObject);
				if (FaceState.IsValid())
				{
					TestTrue(TEXT("The first-run face state evaluates"), FaceState->Evaluate().Vertices.Num() > 0);
				}
			});

			It("Migrate a legacy state pair by re-deriving the face from the body", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				// HydrateStates only runs this migration for serialization version 1, and no available test
				// data provides such a buffer. Drive the migration directly on a current state pair instead.
				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}

				AddInfo(FString::Printf(TEXT("Archetype face state serialization version is %i (the migration is dispatched for version 1 only)."), FaceState->GetInternalSerializationVersion()));
				TestFalse(TEXT("The archetype face state is not a legacy version-1 state"), FaceState->GetInternalSerializationVersion() == 1);

				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*FaceState);
				const FSharedBuffer BodyBefore = SkelMeshToolTest::SerializeBodyState(*BodyState);

				TestTrue(TEXT("Migration reports success"), StateOps::MigrateLegacyV1States(*SharedModels, *FaceState, *BodyState));

				// The migration rewrites both states: the face is refitted to parts derived from the body, and
				// the body mesh takes the migrated head vertices.
				TestTrue(TEXT("Face state was modified"), SkelMeshToolTest::BuffersDiffer(FaceBefore, SkelMeshToolTest::SerializeFaceState(*FaceState)));
				TestTrue(TEXT("Body state was modified"), SkelMeshToolTest::BuffersDiffer(BodyBefore, SkelMeshToolTest::SerializeBodyState(*BodyState)));
				TestTrue(TEXT("Face state still evaluates"), FaceState->Evaluate().Vertices.Num() > 0);
				TestTrue(TEXT("Body state still evaluates"), BodyState->GetVerticesAndVertexNormals().Vertices.Num() > 0);

				// Not asserted: comparing the migrated head against "body vertex N" needs a head-to-body
				// vertex mapping this tier does not expose. The two were measured 171 cm apart; they are
				// not the same point.

				// Not asserted: FMetaHumanCharacterIdentity::FSettings::UseCompatibilityEvaluation() negates
				// what SetCompatibilityEvaluation() stored, so the getter cannot confirm what the setter wrote.
			});
		});

		Describe("Read-only queries", [this]()
		{
			It("Evaluate face gizmos consistently with the long-hand form", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				const TArray<FVector3f> Gizmos = StateOps::EvaluateFaceGizmos(*FaceState);
				TestEqual(TEXT("Gizmo count matches the state"), Gizmos.Num(), FaceState->NumGizmos());
				TestTrue(TEXT("At least one gizmo"), Gizmos.Num() > 0);

				for (const FVector3f& Gizmo : Gizmos)
				{
					if (Gizmo.ContainsNaN())
					{
						AddError(TEXT("Gizmo position contains NaN"));
						break;
					}
				}

				// The two-argument form must agree exactly with the convenience form. The drag path relies on it.
				const TArray<FVector3f> FromVertices = StateOps::EvaluateFaceGizmosFromVertices(*FaceState, FaceState->Evaluate().Vertices);
				TestTrue(TEXT("EvaluateFaceGizmos equals EvaluateFaceGizmosFromVertices"), SkelMeshToolTest::CompareVertices(Gizmos, FromVertices, 0.0f));
			});

			It("Evaluate gizmos and landmarks deterministically", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				// Compare two independently created states rather than two calls on the same one. The model
				// caches its evaluation, so a repeat call would trivially match itself.
				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FFaceState> SecondState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid() || !SecondState.IsValid())
				{
					return;
				}

				FaceState->AddLandmark(0);
				SecondState->AddLandmark(0);

				const TArray<FVector3f> FirstGizmos = StateOps::EvaluateFaceGizmos(*FaceState);
				const TArray<FVector3f> FirstLandmarks = StateOps::EvaluateFaceLandmarks(*FaceState);
				TestTrue(TEXT("Gizmo evaluation produced data"), FirstGizmos.Num() > 0);
				TestTrue(TEXT("Landmark evaluation produced data"), FirstLandmarks.Num() > 0);

				TestTrue(TEXT("Gizmo evaluation is deterministic across separately created states"),
					SkelMeshToolTest::CompareVertices(FirstGizmos, StateOps::EvaluateFaceGizmos(*SecondState), 0.0f));
				TestTrue(TEXT("Landmark evaluation is deterministic across separately created states"),
					SkelMeshToolTest::CompareVertices(FirstLandmarks, StateOps::EvaluateFaceLandmarks(*SecondState), 0.0f));
			});

			It("Evaluate face landmarks consistently with the long-hand form", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				// The archetype may have no landmarks; add one so the query has data.
				FaceState->AddLandmark(0);

				const TArray<FVector3f> Landmarks = StateOps::EvaluateFaceLandmarks(*FaceState);
				TestTrue(TEXT("The added landmark is present"), Landmarks.Num() > 0);
				TestEqual(TEXT("Landmark count matches the state"), Landmarks.Num(), FaceState->NumLandmarks());

				const TArray<FVector3f> FromVertices = StateOps::EvaluateFaceLandmarksFromVertices(*FaceState, FaceState->Evaluate().Vertices);
				TestTrue(TEXT("EvaluateFaceLandmarks equals EvaluateFaceLandmarksFromVertices"), SkelMeshToolTest::CompareVertices(Landmarks, FromVertices, 0.0f));
			});

			It("Return the expected number of body region gizmos", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				// Pinned by the CoreTechLib suite for the MetaHuman body model (TitanLibTests.cpp), so this is
				// a shared contract rather than a number invented here.
				constexpr int32 ExpectedBodyRegionGizmoCount = 27;
				TestEqual(FString::Printf(TEXT("Body region gizmo count (%i, pinned by MetaHumanCharacterEditor TitanLibTests.cpp)"), ExpectedBodyRegionGizmoCount),
					StateOps::GetBodyGizmos(*BodyState).Num(), ExpectedBodyRegionGizmoCount);
			});

			It("Report body constraints with a stable order under height scaling", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				const TArray<FMetaHumanCharacterBodyConstraint> Unscaled = StateOps::GetBodyConstraints(*BodyState, /*bInScaleWithHeight*/ false);
				const TArray<FMetaHumanCharacterBodyConstraint> Scaled = StateOps::GetBodyConstraints(*BodyState, /*bInScaleWithHeight*/ true);

				TestTrue(TEXT("At least one constraint"), Unscaled.Num() > 0);
				TestEqual(TEXT("Constraint count is independent of height scaling"), Scaled.Num(), Unscaled.Num());

				// Callers address constraints by position, so the name order is part of the contract.
				bool bNamesMatch = Scaled.Num() == Unscaled.Num();
				for (int32 Index = 0; bNamesMatch && Index < Unscaled.Num(); ++Index)
				{
					bNamesMatch = Unscaled[Index].Name == Scaled[Index].Name;
				}
				TestTrue(TEXT("Constraint order is stable"), bNamesMatch);

				for (const FMetaHumanCharacterBodyConstraint& Constraint : Unscaled)
				{
					TestTrue(FString::Printf(TEXT("Constraint '%s' has a sane measurement range"), *Constraint.Name.ToString()),
						Constraint.MinMeasurement <= Constraint.MaxMeasurement);
				}

				// Prove bInScaleWithHeight actually reaches the model, since only count and name order were
				// compared above.
				int32 ScaledRangeDifferences = 0;
				for (int32 Index = 0; Index < Unscaled.Num() && Index < Scaled.Num(); ++Index)
				{
					if (!FMath::IsNearlyEqual(Unscaled[Index].MinMeasurement, Scaled[Index].MinMeasurement) ||
						!FMath::IsNearlyEqual(Unscaled[Index].MaxMeasurement, Scaled[Index].MaxMeasurement))
					{
						++ScaledRangeDifferences;
					}
				}
				AddInfo(FString::Printf(TEXT("%i of %i constraints report a different measurement range when scaled with height."), ScaledRangeDifferences, Unscaled.Num()));
				TestTrue(TEXT("Scaling with height changes at least one measurement range"), ScaledRangeDifferences > 0);
			});

			It("Overwrite pre-existing data in the face coefficients out-param", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				TArray<float> Fresh;
				StateOps::GetFaceModelCoefficients(*FaceState, Fresh);
				TestTrue(TEXT("Coefficients returned"), Fresh.Num() > 0);

				// Junk in the out-param must not survive or shift the result (append instead of assign is the
				// classic regression here).
				TArray<float> PreFilled = { -1.0f, -2.0f, -3.0f, -4.0f, -5.0f, -6.0f, -7.0f };
				StateOps::GetFaceModelCoefficients(*FaceState, PreFilled);

				TestEqual(TEXT("Out-param length matches a fresh call"), PreFilled.Num(), Fresh.Num());
				bool bContentsMatch = PreFilled.Num() == Fresh.Num();
				for (int32 Index = 0; bContentsMatch && Index < Fresh.Num(); ++Index)
				{
					bContentsMatch = PreFilled[Index] == Fresh[Index];
				}
				TestTrue(TEXT("Out-param contents match a fresh call"), bContentsMatch);
			});

			It("Report the body global delta scale without aliasing other states", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				const float Original = StateOps::GetBodyGlobalDeltaScale(*BodyState);

				// Pick a scale provably different from the original, whatever the archetype default is.
				const float CopyDeltaScale = FMath::IsNearlyEqual(Original, 0.5f) ? 0.25f : 0.5f;
				TestFalse(TEXT("The copy's delta scale equals the original (fixture cannot distinguish copy from original)"), FMath::IsNearlyEqual(CopyDeltaScale, Original));

				FBodyState Copy(*BodyState);
				Copy.SetGlobalDeltaScale(CopyDeltaScale);

				TestEqual(TEXT("Original delta scale unaffected by a copy"), StateOps::GetBodyGlobalDeltaScale(*BodyState), Original);
				TestEqual(TEXT("Copy reports its own delta scale"), StateOps::GetBodyGlobalDeltaScale(Copy), CopyDeltaScale);
			});

			It("Leave the state unchanged for every query", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				const UMetaHumanSkeletalMeshEditTool::FIdentityModels& Models = *SharedModels;

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}

				// Check both channels: a byte comparison alone is blind to anything the state holds but does not
				// serialize (variant weights, expression activations), so the evaluated geometry is checked too.
				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*FaceState);
				const FSharedBuffer BodyBefore = SkelMeshToolTest::SerializeBodyState(*BodyState);
				const TArray<FVector3f> FaceGeometryBefore = FaceState->Evaluate().Vertices;
				const TArray<FVector3f> BodyGeometryBefore = BodyState->GetVerticesAndVertexNormals().Vertices;

				TestTrue(TEXT("The face state evaluates to vertices"), FaceGeometryBefore.Num() > 0);
				TestTrue(TEXT("The body state evaluates to vertices"), BodyGeometryBefore.Num() > 0);

				StateOps::EvaluateFaceGizmos(*FaceState);
				StateOps::EvaluateFaceLandmarks(*FaceState);
				TArray<float> Coefficients;
				StateOps::GetFaceModelCoefficients(*FaceState, Coefficients);
				StateOps::GetBodyGizmos(*BodyState);
				StateOps::GetBodyConstraints(*BodyState, /*bInScaleWithHeight*/ true);
				StateOps::GetBodyGlobalDeltaScale(*BodyState);

				const TMap<FString, float> Measurements = StateOps::GetFaceAndBodyMeasurements(Models, *FaceState, *BodyState);
				AddInfo(FString::Printf(TEXT("Face and body measurements reported: %i."), Measurements.Num()));
				TestTrue(TEXT("Measurements were reported"), Measurements.Num() > 0);

				TestTrue(TEXT("Face state unchanged by queries"), SkelMeshToolTest::AreBuffersEqual(FaceBefore, SkelMeshToolTest::SerializeFaceState(*FaceState)));
				TestTrue(TEXT("Body state unchanged by queries"), SkelMeshToolTest::AreBuffersEqual(BodyBefore, SkelMeshToolTest::SerializeBodyState(*BodyState)));

				TestTrue(TEXT("Face geometry unchanged by queries"), SkelMeshToolTest::CompareVertices(FaceGeometryBefore, FaceState->Evaluate().Vertices, 0.0f));
				TestTrue(TEXT("Body geometry unchanged by queries"), SkelMeshToolTest::CompareVertices(BodyGeometryBefore, BodyState->GetVerticesAndVertexNormals().Vertices, 0.0f));
			});

			It("Leave the hit out-params untouched when the face ray misses", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				// Documented contract: on a miss the out-params keep whatever the caller
				// had, so callers must gate on the return value.
				const FVector VertexSentinel(-12345.0, -23456.0, -34567.0);
				const FVector NormalSentinel(-1.0, -2.0, -3.0);
				FVector HitVertex = VertexSentinel;
				FVector HitNormal = NormalSentinel;

				const FRay MissRay(FVector(1.0e6, 1.0e6, 1.0e6), FVector(1.0, 0.0, 0.0), /*bIsDirectionNormalized*/ true);
				const int32 HitVertexId = StateOps::SelectFaceVertex(*FaceState, MissRay, HitVertex, HitNormal);

				TestEqual(TEXT("Miss reports INDEX_NONE"), HitVertexId, static_cast<int32>(INDEX_NONE));
				TestEqual(TEXT("Hit vertex out-param untouched on a miss"), HitVertex, VertexSentinel);
				TestEqual(TEXT("Hit normal out-param untouched on a miss"), HitNormal, NormalSentinel);
			});

			It("Return a real face vertex, in state space, when the ray hits", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				const UMetaHumanSkeletalMeshEditTool::FIdentityModels& Models = *SharedModels;

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				const int32 DnaHeadMeshIndex = SkelMeshToolTest::GetHeadPartDnaMeshIndices()[EHeadFitToTargetMeshes::Head];
				const int32 NumHeadVertices = StateOps::GetNumFaceLOD0MeshVertices(Models, EHeadFitToTargetMeshes::Head);
				if (NumHeadVertices <= 0)
				{
					AddError(TEXT("Face model reported no head vertices"));
					return;
				}
				const TArray<FVector3f> EvaluatedVertices = FaceState->Evaluate().Vertices;
				if (EvaluatedVertices.Num() < NumHeadVertices)
				{
					AddError(FString::Printf(TEXT("The face state evaluated %i vertices, fewer than the %i the model reports for the head"), EvaluatedVertices.Num(), NumHeadVertices));
					return;
				}

				const TArray<FVector3f> HeadVertices = SkelMeshToolTest::HarvestFacePartVertices(*FaceState, EvaluatedVertices, DnaHeadMeshIndex, NumHeadVertices);

				// Aim through a known vertex from several directions: the axis convention is not part of this
				// contract, but at least one ray through a real vertex must hit it.
				const FVector3f Target = HeadVertices[NumHeadVertices / 2];

				int32 HitCount = 0;
				for (const FVector& Axis : SkelMeshToolTest::GetCardinalAxes())
				{
					const FVector TargetPosition(Target);
					const FRay Ray(TargetPosition + Axis * 500.0, -Axis, /*bIsDirectionNormalized*/ true);

					FVector HitVertex = FVector::ZeroVector;
					FVector HitNormal = FVector::ZeroVector;
					const int32 HitVertexId = StateOps::SelectFaceVertex(*FaceState, Ray, HitVertex, HitNormal);
					if (HitVertexId == INDEX_NONE)
					{
						continue;
					}
					++HitCount;

					// The identifier is a head-part index, not an index into the whole evaluated set.
					TestTrue(FString::Printf(TEXT("Hit vertex id %i is within the head vertex range [0, %i)"), HitVertexId, NumHeadVertices),
						HitVertexId >= 0 && HitVertexId < NumHeadVertices);

					// The reported position must be the head-part vertex identified by the returned index, in the same
					// space the ray was cast in.
					const FVector3f HitVertexF(HitVertex);
					if (HitVertexId >= 0 && HitVertexId < NumHeadVertices)
					{
						const float DistanceToIdentifiedVertex = (HeadVertices[HitVertexId] - HitVertexF).Size();
						TestTrue(FString::Printf(TEXT("Reported hit is the vertex the id identifies (%f cm)"), DistanceToIdentifiedVertex),
							DistanceToIdentifiedVertex <= 1.0f);
					}

					const double DistanceToRay = FMath::PointDistToLine(HitVertex, Ray.Direction, Ray.Origin);
					TestTrue(FString::Printf(TEXT("Reported hit lies near the cast ray (%f cm)"), (float)DistanceToRay), DistanceToRay <= 5.0);

					TestTrue(FString::Printf(TEXT("Hit normal is unit length (%f)"), HitNormal.Size()), FMath::IsNearlyEqual((float)HitNormal.Size(), 1.0f, 0.01f));
				}

				TestTrue(TEXT("At least one ray through a real vertex hit the face"), HitCount > 0);
			});

			It("Do not change the serialized face state when selecting a vertex", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				// SelectFaceVertex takes a mutable state because the underlying model caches selection data.
				// That cache must not leak into the serialized state or the evaluated geometry.
				const FSharedBuffer Before = SkelMeshToolTest::SerializeFaceState(*FaceState);
				const TArray<FVector3f> GeometryBefore = FaceState->Evaluate().Vertices;

				// A ray that misses never populates the selection cache, so the first ray is aimed through a
				// real head vertex (same construction as the hit test above). The second is a deliberate miss.
				const int32 DnaHeadMeshIndex = SkelMeshToolTest::GetHeadPartDnaMeshIndices()[EHeadFitToTargetMeshes::Head];
				const int32 NumHeadVertices = StateOps::GetNumFaceLOD0MeshVertices(*SharedModels, EHeadFitToTargetMeshes::Head);
				if (NumHeadVertices <= 0 || GeometryBefore.Num() < NumHeadVertices)
				{
					AddError(FString::Printf(TEXT("Face model reports %i head vertices for an evaluated count of %i"), NumHeadVertices, GeometryBefore.Num()));
					return;
				}
				const FVector3f Target = FaceState->GetVertex(GeometryBefore, DnaHeadMeshIndex, NumHeadVertices / 2);

				FVector HitVertex = FVector::ZeroVector;
				FVector HitNormal = FVector::ZeroVector;
				int32 HitCount = 0;
				for (const FVector& Axis : SkelMeshToolTest::GetCardinalAxes())
				{
					const FRay Ray(FVector(Target) + Axis * 500.0, -Axis, /*bIsDirectionNormalized*/ true);
					if (StateOps::SelectFaceVertex(*FaceState, Ray, HitVertex, HitNormal) != INDEX_NONE)
					{
						++HitCount;
					}
				}
				TestTrue(TEXT("At least one selection actually hit, so the cache was populated"), HitCount > 0);

				StateOps::SelectFaceVertex(*FaceState, FRay(FVector(1.0e6, 1.0e6, 1.0e6), FVector(1.0, 0.0, 0.0), true), HitVertex, HitNormal);

				TestTrue(TEXT("Face state unchanged by vertex selection"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeFaceState(*FaceState)));

				TestTrue(TEXT("Face geometry unchanged by vertex selection"), SkelMeshToolTest::CompareVertices(GeometryBefore, FaceState->Evaluate().Vertices, 0.0f));
			});

			It("Select body vertices with the same miss and hit contract", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				const FVector VertexSentinel(-12345.0, -23456.0, -34567.0);
				const FVector NormalSentinel(-1.0, -2.0, -3.0);
				FVector HitVertex = VertexSentinel;
				FVector HitNormal = NormalSentinel;

				const FRay MissRay(FVector(1.0e6, 1.0e6, 1.0e6), FVector(1.0, 0.0, 0.0), true);
				TestEqual(TEXT("Body miss reports INDEX_NONE"), StateOps::SelectBodyVertex(*BodyState, MissRay, HitVertex, HitNormal), static_cast<int32>(INDEX_NONE));
				TestEqual(TEXT("Body hit vertex out-param untouched on a miss"), HitVertex, VertexSentinel);
				TestEqual(TEXT("Body hit normal out-param untouched on a miss"), HitNormal, NormalSentinel);

				// SelectVertex takes the ray in UE space and returns the hit in UE space (it swaps Y/Z on the
				// way in and out). Convert through GetVertex before comparing against the model's internal space.
				constexpr int32 DnaBodyMeshIndex = 0;
				const TArray<FVector3f> StateVertices = BodyState->GetVerticesAndVertexNormals().Vertices;
				const int32 NumBodyVertices = StateOps::GetNumBodyLOD0MeshVertices(*SharedModels, /*bInCombined*/ false);
				if (StateVertices.IsEmpty() || NumBodyVertices <= 0 || StateVertices.Num() < NumBodyVertices)
				{
					AddError(FString::Printf(TEXT("Body state reported %i vertices for a model LOD0 count of %i"), StateVertices.Num(), NumBodyVertices));
					return;
				}

				const TArray<FVector3f> BodyVertices = SkelMeshToolTest::HarvestBodyPartVertices(*BodyState, StateVertices, DnaBodyMeshIndex, NumBodyVertices);

				const FVector3f Target = BodyVertices[BodyVertices.Num() / 2];

				int32 HitCount = 0;
				for (const FVector& Axis : SkelMeshToolTest::GetCardinalAxes())
				{
					const FRay Ray(FVector(Target) + Axis * 500.0, -Axis, true);
					FVector BodyHitVertex = FVector::ZeroVector;
					FVector BodyHitNormal = FVector::ZeroVector;
					const int32 BodyHitVertexId = StateOps::SelectBodyVertex(*BodyState, Ray, BodyHitVertex, BodyHitNormal);
					if (BodyHitVertexId == INDEX_NONE)
					{
						continue;
					}
					++HitCount;

					// The body id is the Titan combined model's internal vertex id (observed above the body-only
					// LOD0 count), which no accessor at this tier can enumerate. Exact vertex identity can only
					// be asserted for the face select, whose id is a documented head-part index. What can be
					// asserted here: the hit lies on the body surface in UE space, near the cast ray.
					const FVector3f BodyHitVertexF(BodyHitVertex);
					float ClosestUeSpace = TNumericLimits<float>::Max();
					for (const FVector3f& Vertex : BodyVertices)
					{
						ClosestUeSpace = FMath::Min(ClosestUeSpace, (Vertex - BodyHitVertexF).Size());
					}
					float ClosestInternalSpace = TNumericLimits<float>::Max();
					for (const FVector3f& Vertex : StateVertices)
					{
						ClosestInternalSpace = FMath::Min(ClosestInternalSpace, (Vertex - BodyHitVertexF).Size());
					}

					TestTrue(FString::Printf(TEXT("Reported body hit lies on the body in UE space (closest LOD0 vertex %f cm)"), ClosestUeSpace), ClosestUeSpace <= 5.0f);
					TestTrue(FString::Printf(TEXT("Reported body hit lies near the cast ray (%f cm)"), (float)FMath::PointDistToLine(BodyHitVertex, Ray.Direction, Ray.Origin)),
						FMath::PointDistToLine(BodyHitVertex, Ray.Direction, Ray.Origin) <= 5.0);
					TestTrue(FString::Printf(TEXT("Hit is reported in UE space, not the model's internal space (UE %f cm vs internal %f cm)"), ClosestUeSpace, ClosestInternalSpace),
						ClosestUeSpace < ClosestInternalSpace);
					TestTrue(FString::Printf(TEXT("Body hit normal is unit length (%f)"), BodyHitNormal.Size()), FMath::IsNearlyEqual((float)BodyHitNormal.Size(), 1.0f, 0.01f));
				}

				TestTrue(TEXT("At least one ray through a real vertex hit the body"), HitCount > 0);
			});

			It("Report model vertex counts for every face part and both body variants", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				const UMetaHumanSkeletalMeshEditTool::FIdentityModels& Models = *SharedModels;

				const TArray<EHeadFitToTargetMeshes> Parts =
				{
					EHeadFitToTargetMeshes::Head,
					EHeadFitToTargetMeshes::LeftEye,
					EHeadFitToTargetMeshes::RightEye,
					EHeadFitToTargetMeshes::Teeth
				};
				for (EHeadFitToTargetMeshes Part : Parts)
				{
					const int32 Count = StateOps::GetNumFaceLOD0MeshVertices(Models, Part);
					TestTrue(FString::Printf(TEXT("Face part %i has vertices (%i)"), (int32)Part, Count), Count > 0);
					TestEqual(FString::Printf(TEXT("Face part %i count is stable"), (int32)Part), StateOps::GetNumFaceLOD0MeshVertices(Models, Part), Count);
				}

				const int32 BodyOnly = StateOps::GetNumBodyLOD0MeshVertices(Models, /*bInCombined*/ false);
				const int32 Combined = StateOps::GetNumBodyLOD0MeshVertices(Models, /*bInCombined*/ true);
				TestTrue(FString::Printf(TEXT("Body vertex count (%i)"), BodyOnly), BodyOnly > 0);
				TestTrue(FString::Printf(TEXT("Combined body+head count (%i) exceeds body only (%i)"), Combined, BodyOnly), Combined > BodyOnly);
			});

			It("Report a body-to-combined mapping that indexes the combined mesh exactly once", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				const UMetaHumanSkeletalMeshEditTool::FIdentityModels& Models = *SharedModels;

				// The conforming extraction scatters body vertices through this mapping, so duplicate or
				// out-of-range entries would silently corrupt the combined vertex array it builds.
				const TArray<int32> Mapping = StateOps::GetBodyToCombinedMapping(Models);
				const int32 BodyOnly = StateOps::GetNumBodyLOD0MeshVertices(Models, /*bInCombined*/ false);
				const int32 Combined = StateOps::GetNumBodyLOD0MeshVertices(Models, /*bInCombined*/ true);

				TestEqual(TEXT("Mapping covers every body vertex"), Mapping.Num(), BodyOnly);

				TSet<int32> Seen;
				Seen.Reserve(Mapping.Num());
				bool bInRange = true;
				bool bUnique = true;
				for (int32 MappedIndex : Mapping)
				{
					bInRange &= MappedIndex >= 0 && MappedIndex < Combined;
					bool bAlreadyPresent = false;
					Seen.Add(MappedIndex, &bAlreadyPresent);
					bUnique &= !bAlreadyPresent;
				}

				TestTrue(TEXT("Mapping entries are within the combined mesh"), bInRange);
				TestTrue(TEXT("Mapping entries are unique"), bUnique);
			});
		});

		Describe("Face editing", [this]()
		{
			It("Leave every input untouched and return a distinct state", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> InputState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!InputState.IsValid())
				{
					return;
				}

				TSharedPtr<const FFaceState> Preset = MakeShared<FFaceState>(*InputState);
				const TArray<TSharedPtr<const FFaceState>> Presets = { Preset };
				const TArray<float> Weights = { 1.0f };

				// One entry per core: the name plus the call under test, checked for both properties below.
				using FCoreInvocation = TFunction<TSharedPtr<FFaceState>(const FFaceState&)>;
				TArray<TPair<FString, FCoreInvocation>> Cores;
				Cores.Emplace(TEXT("SetGizmoPositionCore"), [](const FFaceState& In) { return StateOps::SetGizmoPositionCore(In, 0, FVector3f(1.0f, 0.0f, 0.0f), false, false); });
				Cores.Emplace(TEXT("SetGizmoRotationCore"), [](const FFaceState& In) { return StateOps::SetGizmoRotationCore(In, 0, FVector3f(0.0f, 0.0f, 5.0f), false, false); });
				Cores.Emplace(TEXT("SetGizmoScaleCore"), [](const FFaceState& In) { return StateOps::SetGizmoScaleCore(In, 0, 1.1f, false, false); });
				Cores.Emplace(TEXT("TranslateLandmarkCore"), [](const FFaceState& In) { return StateOps::TranslateLandmarkCore(In, 0, FVector3f(0.5f, 0.0f, 0.0f), false); });
				Cores.Emplace(TEXT("BlendFaceRegionCore"), [&Presets, &Weights](const FFaceState& In) { return StateOps::BlendFaceRegionCore(In, 0, Presets, Weights, EBlendOptions::Both, false); });

				// TranslateLandmarkCore needs a landmark to move.
				InputState->AddLandmark(0);

				for (const TPair<FString, FCoreInvocation>& Core : Cores)
				{
					// Both channels, so a core that modified something unserialized on its input is still caught.
					const FSharedBuffer Before = SkelMeshToolTest::SerializeFaceState(*InputState);
					const TArray<FVector3f> GeometryBefore = InputState->Evaluate().Vertices;
					TSharedPtr<FFaceState> Result = Core.Value(*InputState);

					if (Core.Key == TEXT("BlendFaceRegionCore"))
					{
						TestTrue(FString::Printf(TEXT("%s returned a state"), *Core.Key), Result.IsValid());
						if (!Result.IsValid())
						{
							continue;
						}
					}

					TestTrue(FString::Printf(TEXT("%s does not alias its input"), *Core.Key), Result.Get() != InputState.Get());
					TestTrue(FString::Printf(TEXT("%s leaves its input unchanged"), *Core.Key),
						SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeFaceState(*InputState)));

					TestTrue(FString::Printf(TEXT("%s leaves its input's geometry unchanged"), *Core.Key),
						SkelMeshToolTest::CompareVertices(GeometryBefore, InputState->Evaluate().Vertices, 0.0f));
				}
			});

			It("Change the state and be repeatable from the same snapshot", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> Snapshot = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!Snapshot.IsValid())
				{
					return;
				}

				FVector3f OriginalPosition = FVector3f::ZeroVector;
				Snapshot->GetGizmoPosition(0, OriginalPosition);

				const TSharedRef<FFaceState> First = StateOps::SetGizmoPositionCore(*Snapshot, 0, OriginalPosition + FVector3f(1.0f, 0.0f, 0.0f), false, false);

				FVector3f MovedPosition = FVector3f::ZeroVector;
				First->GetGizmoPosition(0, MovedPosition);
				TestFalse(TEXT("Gizmo position changed"), MovedPosition.Equals(OriginalPosition));
				TestTrue(TEXT("Serialized state changed"), SkelMeshToolTest::BuffersDiffer(SkelMeshToolTest::SerializeFaceState(*Snapshot), SkelMeshToolTest::SerializeFaceState(*First)));

				// The drag loop re-applies the operation to the same snapshot on every mouse move, so repeated
				// calls must not accumulate.
				TSharedPtr<FFaceState> Second = StateOps::SetGizmoPositionCore(*Snapshot, 0, OriginalPosition + FVector3f(1.0f, 0.0f, 0.0f), false, false);
				TSharedPtr<FFaceState> Third = StateOps::SetGizmoPositionCore(*Snapshot, 0, OriginalPosition + FVector3f(1.0f, 0.0f, 0.0f), false, false);
				TestTrue(TEXT("Second application matches the first"), SkelMeshToolTest::AreBuffersEqual(SkelMeshToolTest::SerializeFaceState(*First), SkelMeshToolTest::SerializeFaceState(*Second)));
				TestTrue(TEXT("Third application matches the first"), SkelMeshToolTest::AreBuffersEqual(SkelMeshToolTest::SerializeFaceState(*First), SkelMeshToolTest::SerializeFaceState(*Third)));
			});

			It("Enforce the gizmo position bounds when asked", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> InputState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!InputState.IsValid())
				{
					return;
				}

				FVector3f MinPosition = FVector3f::ZeroVector;
				FVector3f MaxPosition = FVector3f::ZeroVector;
				InputState->GetGizmoPositionBounds(0, MinPosition, MaxPosition, /*InBBoxReduction*/ 0.0f, /*bInExpandToCurrent*/ false);

				// Well outside the permitted range in every axis.
				const FVector3f FarTarget = MaxPosition + FVector3f(1000.0f, 1000.0f, 1000.0f);

				const TSharedRef<FFaceState> Bounded = StateOps::SetGizmoPositionCore(*InputState, 0, FarTarget, false, /*bEnforceBounds*/ true);
				const TSharedRef<FFaceState> Unbounded = StateOps::SetGizmoPositionCore(*InputState, 0, FarTarget, false, /*bEnforceBounds*/ false);

				FVector3f BoundedPosition = FVector3f::ZeroVector;
				Bounded->GetGizmoPosition(0, BoundedPosition);

				constexpr float Tolerance = 0.01f;
				const bool bWithinBounds =
					BoundedPosition.X <= MaxPosition.X + Tolerance && BoundedPosition.X >= MinPosition.X - Tolerance &&
					BoundedPosition.Y <= MaxPosition.Y + Tolerance && BoundedPosition.Y >= MinPosition.Y - Tolerance &&
					BoundedPosition.Z <= MaxPosition.Z + Tolerance && BoundedPosition.Z >= MinPosition.Z - Tolerance;
				TestTrue(FString::Printf(TEXT("Bounded position stays inside the gizmo bounds (%s in [%s .. %s])"),
					*BoundedPosition.ToString(), *MinPosition.ToString(), *MaxPosition.ToString()), bWithinBounds);

				// Checking only the bounded result cannot fail here: if the model clamps regardless, ignoring
				// bEnforceBounds would still pass. What settles it is whether the unbounded result escapes.
				FVector3f UnboundedPosition = FVector3f::ZeroVector;
				Unbounded->GetGizmoPosition(0, UnboundedPosition);
				const bool bUnboundedEscapedBounds =
					UnboundedPosition.X > MaxPosition.X + Tolerance || UnboundedPosition.X < MinPosition.X - Tolerance ||
					UnboundedPosition.Y > MaxPosition.Y + Tolerance || UnboundedPosition.Y < MinPosition.Y - Tolerance ||
					UnboundedPosition.Z > MaxPosition.Z + Tolerance || UnboundedPosition.Z < MinPosition.Z - Tolerance;
				const bool bResultsDiffer = SkelMeshToolTest::BuffersDiffer(SkelMeshToolTest::SerializeFaceState(*Bounded), SkelMeshToolTest::SerializeFaceState(*Unbounded));
				AddInfo(FString::Printf(TEXT("Unbounded position %s against bounds [%s .. %s]."),
					*UnboundedPosition.ToString(), *MinPosition.ToString(), *MaxPosition.ToString()));

				TestTrue(TEXT("The unbounded request escapes the gizmo bounds"), bUnboundedEscapedBounds);
				TestTrue(TEXT("bEnforceBounds is observable: the bounded and unbounded results differ"), bResultsDiffer);
			});

			It("Mirror an edit to the paired gizmo when it is symmetric", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> InputState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!InputState.IsValid())
				{
					return;
				}

				auto CountMovedGizmos = [](const FFaceState& InBefore, const FFaceState& InAfter) -> int32
				{
					const TArray<FVector3f> BeforeGizmos = StateOps::EvaluateFaceGizmos(InBefore);
					const TArray<FVector3f> AfterGizmos = StateOps::EvaluateFaceGizmos(InAfter);
					if (BeforeGizmos.Num() != AfterGizmos.Num())
					{
						return INDEX_NONE;
					}

					int32 MovedCount = 0;
					for (int32 GizmoIndex = 0; GizmoIndex < BeforeGizmos.Num(); ++GizmoIndex)
					{
						if (!BeforeGizmos[GizmoIndex].Equals(AfterGizmos[GizmoIndex], 0.01f))
						{
							++MovedCount;
						}
					}
					return MovedCount;
				};

				// A gizmo on the mirror plane has no partner, so a symmetric edit there legitimately moves the
				// same gizmos as a one-sided edit. What must hold: at least one laterally paired gizmo exists,
				// and mirroring never moves fewer gizmos than the one-sided edit.
				const int32 GizmosToScan = FMath::Min(InputState->NumGizmos(), 16);
				int32 PairedGizmoIndex = INDEX_NONE;
				int32 PairedAsymmetricMoved = 0;
				int32 PairedSymmetricMoved = 0;
				int32 MidlineGizmoCount = 0;
				bool bMirroringLostGizmos = false;

				for (int32 GizmoIndex = 0; GizmoIndex < GizmosToScan; ++GizmoIndex)
				{
					const TSharedRef<FFaceState> Asymmetric = StateOps::SetGizmoScaleCore(*InputState, GizmoIndex, 1.3f, /*bSymmetric*/ false, false);
					const TSharedRef<FFaceState> Symmetric = StateOps::SetGizmoScaleCore(*InputState, GizmoIndex, 1.3f, /*bSymmetric*/ true, false);

					const int32 AsymmetricMoved = CountMovedGizmos(*InputState, *Asymmetric);
					const int32 SymmetricMoved = CountMovedGizmos(*InputState, *Symmetric);

					if (AsymmetricMoved == INDEX_NONE || SymmetricMoved == INDEX_NONE)
					{
						AddError(FString::Printf(TEXT("Gizmo %i: the gizmo count changed between evaluations, so the mirrored comparison is meaningless"), GizmoIndex));
						return;
					}

					if (SymmetricMoved < AsymmetricMoved)
					{
						bMirroringLostGizmos = true;
						AddError(FString::Printf(TEXT("Gizmo %i moved %i gizmos asymmetrically but only %i when mirrored"), GizmoIndex, AsymmetricMoved, SymmetricMoved));
					}
					else if (SymmetricMoved > AsymmetricMoved)
					{
						if (PairedGizmoIndex == INDEX_NONE)
						{
							PairedGizmoIndex = GizmoIndex;
							PairedAsymmetricMoved = AsymmetricMoved;
							PairedSymmetricMoved = SymmetricMoved;
						}
					}
					else
					{
						++MidlineGizmoCount;
					}
				}

				AddInfo(FString::Printf(TEXT("Scanned %i gizmos: %i behaved as midline (symmetric == asymmetric), first paired gizmo %i moved %i vs %i."),
					GizmosToScan, MidlineGizmoCount, PairedGizmoIndex, PairedAsymmetricMoved, PairedSymmetricMoved));

				TestFalse(TEXT("Mirroring never moves fewer gizmos than a one-sided edit"), bMirroringLostGizmos);
				TestTrue(TEXT("At least one gizmo has a mirrored partner"), PairedGizmoIndex != INDEX_NONE);
				TestTrue(TEXT("The paired gizmo moves strictly more gizmos when mirrored"), PairedSymmetricMoved > PairedAsymmetricMoved);
			});

			It("Plumb the rotation and scale arguments through", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> InputState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!InputState.IsValid())
				{
					return;
				}

				// Three distinct arguments must yield three distinct states. An ignored or overwritten argument collapses them.
				const FSharedBuffer RotationA = SkelMeshToolTest::SerializeFaceState(*StateOps::SetGizmoRotationCore(*InputState, 0, FVector3f(0.0f, 0.0f, 3.0f), false, false));
				const FSharedBuffer RotationB = SkelMeshToolTest::SerializeFaceState(*StateOps::SetGizmoRotationCore(*InputState, 0, FVector3f(0.0f, 0.0f, 9.0f), false, false));
				const FSharedBuffer RotationC = SkelMeshToolTest::SerializeFaceState(*StateOps::SetGizmoRotationCore(*InputState, 0, FVector3f(3.0f, 0.0f, 0.0f), false, false));
				TestTrue(TEXT("Rotation magnitude is plumbed"), SkelMeshToolTest::BuffersDiffer(RotationA, RotationB));
				TestTrue(TEXT("Rotation axis is plumbed"), SkelMeshToolTest::BuffersDiffer(RotationA, RotationC));

				const FSharedBuffer ScaleA = SkelMeshToolTest::SerializeFaceState(*StateOps::SetGizmoScaleCore(*InputState, 0, 1.1f, false, false));
				const FSharedBuffer ScaleB = SkelMeshToolTest::SerializeFaceState(*StateOps::SetGizmoScaleCore(*InputState, 0, 1.4f, false, false));
				TestTrue(TEXT("Scale is plumbed"), SkelMeshToolTest::BuffersDiffer(ScaleA, ScaleB));
			});

			It("Translate the requested landmark", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> InputState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!InputState.IsValid())
				{
					return;
				}

				InputState->AddLandmark(0);
				if (InputState->NumLandmarks() <= 0)
				{
					AddError(TEXT("Failed to add a landmark to the face state"));
					return;
				}

				const TArray<FVector3f> LandmarksBefore = StateOps::EvaluateFaceLandmarks(*InputState);
				const FVector3f Delta(1.0f, 0.0f, 0.0f);

				const TSharedRef<FFaceState> Result = StateOps::TranslateLandmarkCore(*InputState, 0, Delta, /*bSymmetric*/ false);

				const TArray<FVector3f> LandmarksAfter = StateOps::EvaluateFaceLandmarks(*Result);
				TestEqual(TEXT("Landmark count is unchanged"), LandmarksAfter.Num(), LandmarksBefore.Num());
				if (LandmarksBefore.IsEmpty() || LandmarksAfter.Num() != LandmarksBefore.Num())
				{
					return;
				}

				// The solver decides how far the surface follows the request, so the assertion is that
				// the landmark moved a plausible amount. The exact figure is reported for reference.
				const float MovedDistance = (LandmarksAfter[0] - LandmarksBefore[0]).Size();
				AddInfo(FString::Printf(TEXT("Landmark 0 moved %f cm for a requested delta of %f cm."), MovedDistance, Delta.Size()));
				TestTrue(TEXT("The landmark moved"), MovedDistance > UE_KINDA_SMALL_NUMBER);
				TestTrue(TEXT("The landmark did not move an implausible distance"), MovedDistance < Delta.Size() * 10.0f);
			});

			It("Blend a face region towards the preset as the weight rises", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> StartState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!StartState.IsValid())
				{
					return;
				}

				TSharedPtr<const FFaceState> Preset = StateOps::SetGizmoScaleCore(*StartState, 0, 1.5f, false, false);
				const TArray<TSharedPtr<const FFaceState>> Presets = { Preset };

				const TArray<float> ZeroWeight = { 0.0f };
				const TArray<float> FullWeight = { 1.0f };

				TSharedPtr<FFaceState> AtZero = StateOps::BlendFaceRegionCore(*StartState, 0, Presets, ZeroWeight, EBlendOptions::Both, false);
				TSharedPtr<FFaceState> AtFull = StateOps::BlendFaceRegionCore(*StartState, 0, Presets, FullWeight, EBlendOptions::Both, false);
				if (!AtZero.IsValid() || !AtFull.IsValid())
				{
					AddError(TEXT("BlendFaceRegionCore returned no state"));
					return;
				}

				TestTrue(TEXT("A full-weight blend differs from a zero-weight blend"),
					SkelMeshToolTest::BuffersDiffer(SkelMeshToolTest::SerializeFaceState(*AtZero), SkelMeshToolTest::SerializeFaceState(*AtFull)));

				// The blended region should end up closer to the preset than the start state was.
				float StartToPreset = 0.0f;
				float BlendedToPreset = 0.0f;
				SkelMeshToolTest::CompareVertices(StateOps::EvaluateFaceGizmos(*StartState), StateOps::EvaluateFaceGizmos(*Preset), 0.0f, StartToPreset);
				SkelMeshToolTest::CompareVertices(StateOps::EvaluateFaceGizmos(*AtFull), StateOps::EvaluateFaceGizmos(*Preset), 0.0f, BlendedToPreset);
				AddInfo(FString::Printf(TEXT("Max gizmo deviation from the preset: start %f, fully blended %f."), StartToPreset, BlendedToPreset));
				TestTrue(TEXT("A full-weight blend moves towards the preset"), BlendedToPreset < StartToPreset);
			});

			It("Skip null preset entries without shifting the weights", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> StartState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!StartState.IsValid())
				{
					return;
				}

				TSharedPtr<const FFaceState> Preset = StateOps::SetGizmoScaleCore(*StartState, 0, 1.5f, false, false);

				// A null entry is dropped, and each surviving preset keeps its own weight. The weights are not
				// compacted along with the presets.
				const TArray<TSharedPtr<const FFaceState>> WithNull = { nullptr, Preset };
				const TArray<float> Weights = { 0.1f, 0.9f };
				TSharedPtr<FFaceState> Result = StateOps::BlendFaceRegionCore(*StartState, 0, WithNull, Weights, EBlendOptions::Both, false);

				const TArray<TSharedPtr<const FFaceState>> WithoutNull = { Preset };
				const TArray<float> SecondWeightOnly = { 0.9f };
				TSharedPtr<FFaceState> Expected = StateOps::BlendFaceRegionCore(*StartState, 0, WithoutNull, SecondWeightOnly, EBlendOptions::Both, false);

				if (!Result.IsValid() || !Expected.IsValid())
				{
					AddError(TEXT("BlendFaceRegionCore returned no state"));
					return;
				}

				TestTrue(TEXT("The null entry is skipped and the surviving preset keeps its own weight"),
					SkelMeshToolTest::AreBuffersEqual(SkelMeshToolTest::SerializeFaceState(*Result), SkelMeshToolTest::SerializeFaceState(*Expected)));
			});

			It("Reject a face blend with fewer weights than presets", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				AddExpectedError(TEXT("Face region blend rejected"), EAutomationExpectedErrorFlags::Contains, 1);

				TSharedPtr<FFaceState> StartState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!StartState.IsValid())
				{
					return;
				}

				TSharedPtr<const FFaceState> Preset = MakeShared<FFaceState>(*StartState);
				const TArray<TSharedPtr<const FFaceState>> Presets = { Preset, Preset };
				const TArray<float> TooFewWeights = { 1.0f };

				// Indexing the weights in lockstep with the presets would read out of bounds here, which is why
				// the core rejects the request instead of blending.
				const FSharedBuffer Before = SkelMeshToolTest::SerializeFaceState(*StartState);
				TSharedPtr<FFaceState> Result = StateOps::BlendFaceRegionCore(*StartState, 0, Presets, TooFewWeights, EBlendOptions::Both, false);

				TestFalse(TEXT("Mismatched blend is rejected"), Result.IsValid());
				TestTrue(TEXT("Rejected blend leaves the start state untouched"),
					SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeFaceState(*StartState)));
			});

			It("Reject a face blend with no presets", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				AddExpectedError(TEXT("Face region blend rejected"), EAutomationExpectedErrorFlags::Contains, 2);

				TSharedPtr<FFaceState> StartState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!StartState.IsValid())
				{
					return;
				}

				const TArray<TSharedPtr<const FFaceState>> NoPresets;
				const TArray<float> NoWeights;
				const TArray<float> SomeWeights = { 1.0f };

				// The no-presets case was treated as a no-op. The core reports it so the caller does not reproduce
				// or broadcast a state that never changed.
				TestFalse(TEXT("Empty presets with empty weights is rejected"), StateOps::BlendFaceRegionCore(*StartState, 0, NoPresets, NoWeights, EBlendOptions::Both, false).IsValid());
				TestFalse(TEXT("Empty presets with weights is rejected"), StateOps::BlendFaceRegionCore(*StartState, 0, NoPresets, SomeWeights, EBlendOptions::Both, false).IsValid());
			});
		});

		Describe("Body editing", [this]()
		{
			It("Leave input untouched and return a changed, distinct state", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> StartState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!StartState.IsValid())
				{
					return;
				}

				// A region blend only has something to do if the preset differs in a way it acts on. A global
				// delta-scale change is not enough, so the preset is reshaped through a body constraint.
				TSharedPtr<const FBodyState> Preset = SkelMeshToolTest::RequireDistinctPreset(*this, *StartState);
				if (!Preset.IsValid())
				{
					return;
				}

				const TArray<TSharedPtr<const FBodyState>> Presets = { Preset };
				const TArray<float> Weights = { 0.75f };

				const FSharedBuffer Before = SkelMeshToolTest::SerializeBodyState(*StartState);
				const TArray<FVector3f> StartGeometry = StartState->GetVerticesAndVertexNormals().Vertices;
				TSharedPtr<FBodyState> Result = StateOps::BlendBodyRegionCore(*StartState, 0, EBodyBlendOptions::Both, Presets, Weights);

				TestTrue(TEXT("Blend returned a state"), Result.IsValid());
				if (!Result.IsValid())
				{
					return;
				}
				TestTrue(TEXT("Result does not alias the input"), Result.Get() != StartState.Get());
				TestTrue(TEXT("Input is unchanged"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeBodyState(*StartState)));
				TestTrue(TEXT("Input geometry is unchanged"), SkelMeshToolTest::CompareVertices(StartGeometry, StartState->GetVerticesAndVertexNormals().Vertices, 0.0f));

				// A body blend replaces the underlying model state, so it must show up in both the evaluated
				// geometry and the serialized bytes. Asserting both catches a preset the blend cannot act on.
				float ResultDelta = 0.0f;
				const bool bGeometryChanged = SkelMeshToolTest::VerticesDiffer(StartState->GetVerticesAndVertexNormals().Vertices, Result->GetVerticesAndVertexNormals().Vertices, 0.0f, ResultDelta);
				const bool bBytesChanged = SkelMeshToolTest::BuffersDiffer(Before, SkelMeshToolTest::SerializeBodyState(*Result));
				AddInfo(FString::Printf(TEXT("Blend result vs start: geometry %s (max %f cm), serialized bytes %s."),
					bGeometryChanged ? TEXT("differs") : TEXT("identical"), ResultDelta,
					bBytesChanged ? TEXT("differ") : TEXT("identical")));
				TestTrue(TEXT("The blend changed the evaluated geometry"), bGeometryChanged);
				TestTrue(TEXT("The blend changed the serialized state"), bBytesChanged);
			});

			It("Be repeatable from the same snapshot", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> Snapshot = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!Snapshot.IsValid())
				{
					return;
				}

				TSharedPtr<const FBodyState> Preset = SkelMeshToolTest::RequireDistinctPreset(*this, *Snapshot);
				if (!Preset.IsValid())
				{
					return;
				}

				const TArray<TSharedPtr<const FBodyState>> Presets = { Preset };
				const TArray<float> Weights = { 0.6f };

				TSharedPtr<FBodyState> First = StateOps::BlendBodyRegionCore(*Snapshot, 0, EBodyBlendOptions::Both, Presets, Weights);
				TSharedPtr<FBodyState> Second = StateOps::BlendBodyRegionCore(*Snapshot, 0, EBodyBlendOptions::Both, Presets, Weights);
				if (!First.IsValid() || !Second.IsValid())
				{
					AddError(TEXT("BlendBodyRegionCore returned no state"));
					return;
				}

				TestTrue(TEXT("Repeated blends from one snapshot agree"),
					SkelMeshToolTest::CompareVertices(First->GetVerticesAndVertexNormals().Vertices, Second->GetVerticesAndVertexNormals().Vertices, 0.0f));
			});

			It("Distinguish the blend options", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> StartState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!StartState.IsValid())
				{
					return;
				}

				TSharedPtr<const FBodyState> Preset = SkelMeshToolTest::RequireDistinctPreset(*this, *StartState);
				if (!Preset.IsValid())
				{
					return;
				}

				const TArray<TSharedPtr<const FBodyState>> Presets = { Preset };
				const TArray<float> Weights = { 1.0f };

				// A dropped or mis-mapped option argument would collapse these three into one result.
				TSharedPtr<FBodyState> Skeleton = StateOps::BlendBodyRegionCore(*StartState, 0, EBodyBlendOptions::Skeleton, Presets, Weights);
				TSharedPtr<FBodyState> Shape = StateOps::BlendBodyRegionCore(*StartState, 0, EBodyBlendOptions::Shape, Presets, Weights);
				TSharedPtr<FBodyState> Both = StateOps::BlendBodyRegionCore(*StartState, 0, EBodyBlendOptions::Both, Presets, Weights);
				if (!Skeleton.IsValid() || !Shape.IsValid() || !Both.IsValid())
				{
					AddError(TEXT("BlendBodyRegionCore returned no state"));
					return;
				}

				float SkeletonVsShape = 0.0f;
				float SkeletonVsBoth = 0.0f;
				float ShapeVsBoth = 0.0f;
				const bool bSkeletonDiffersFromShape = SkelMeshToolTest::VerticesDiffer(Skeleton->GetVerticesAndVertexNormals().Vertices, Shape->GetVerticesAndVertexNormals().Vertices, 0.0f, SkeletonVsShape);
				const bool bSkeletonDiffersFromBoth = SkelMeshToolTest::VerticesDiffer(Skeleton->GetVerticesAndVertexNormals().Vertices, Both->GetVerticesAndVertexNormals().Vertices, 0.0f, SkeletonVsBoth);
				const bool bShapeDiffersFromBoth = SkelMeshToolTest::VerticesDiffer(Shape->GetVerticesAndVertexNormals().Vertices, Both->GetVerticesAndVertexNormals().Vertices, 0.0f, ShapeVsBoth);
				AddInfo(FString::Printf(TEXT("Max vertex deltas: Skeleton vs Shape %f, Skeleton vs Both %f, Shape vs Both %f."), SkeletonVsShape, SkeletonVsBoth, ShapeVsBoth));

				TestTrue(TEXT("Skeleton differs from Shape"), bSkeletonDiffersFromShape);
				TestTrue(TEXT("Skeleton differs from Both"), bSkeletonDiffersFromBoth);

				// Shape and Both can legitimately agree here: this preset was reshaped through a measurement
				// constraint alone, so Both has no additional skeletal difference to fold in.
			});

			It("Recompute the region gizmos with the blended vertices", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> StartState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!StartState.IsValid())
				{
					return;
				}

				TSharedPtr<const FBodyState> Preset = SkelMeshToolTest::RequireDistinctPreset(*this, *StartState);
				if (!Preset.IsValid())
				{
					return;
				}

				const TArray<TSharedPtr<const FBodyState>> Presets = { Preset };
				const TArray<float> Weights = { 1.0f };

				const TArray<FVector3f> GizmosBefore = StateOps::GetBodyGizmos(*StartState);
				const TArray<FVector3f> VerticesBefore = StartState->GetVerticesAndVertexNormals().Vertices;

				TSharedPtr<FBodyState> Result = StateOps::BlendBodyRegionCore(*StartState, 0, EBodyBlendOptions::Both, Presets, Weights);
				if (!Result.IsValid())
				{
					AddError(TEXT("BlendBodyRegionCore returned no state"));
					return;
				}

				// Gizmos are derived from the body vertices, so a blend that moves the mesh but leaves the
				// gizmos stale would desynchronize the UI handles from the geometry.
				float VertexDelta = 0.0f;
				float GizmoDelta = 0.0f;
				const bool bVerticesMoved = SkelMeshToolTest::VerticesDiffer(VerticesBefore, Result->GetVerticesAndVertexNormals().Vertices, 0.0f, VertexDelta);
				const bool bGizmosMoved = SkelMeshToolTest::VerticesDiffer(GizmosBefore, StateOps::GetBodyGizmos(*Result), 0.0f, GizmoDelta);
				AddInfo(FString::Printf(TEXT("Blend moved vertices by up to %f cm and gizmos by up to %f cm."), VertexDelta, GizmoDelta));

				TestTrue(TEXT("The blend moved the body vertices"), bVerticesMoved);
				TestTrue(TEXT("The blend moved the region gizmos too"), bGizmosMoved);
			});

			It("Reject a body blend with mismatched or empty presets", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				AddExpectedError(TEXT("Body region blend rejected"), EAutomationExpectedErrorFlags::Contains, 2);

				TSharedPtr<FBodyState> StartState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!StartState.IsValid())
				{
					return;
				}

				TSharedPtr<const FBodyState> Preset = MakeShared<FBodyState>(*StartState);
				const TArray<TSharedPtr<const FBodyState>> TwoPresets = { Preset, Preset };
				const TArray<float> OneWeight = { 1.0f };
				const TArray<TSharedPtr<const FBodyState>> NoPresets;
				const TArray<float> NoWeights;

				const FSharedBuffer Before = SkelMeshToolTest::SerializeBodyState(*StartState);
				TestFalse(TEXT("Mismatched blend is rejected"), StateOps::BlendBodyRegionCore(*StartState, 0, EBodyBlendOptions::Both, TwoPresets, OneWeight).IsValid());
				TestFalse(TEXT("Empty blend is rejected"), StateOps::BlendBodyRegionCore(*StartState, 0, EBodyBlendOptions::Both, NoPresets, NoWeights).IsValid());
				TestTrue(TEXT("Rejected blends leave the start state untouched"),
					SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeBodyState(*StartState)));
			});
		});

		Describe("Face evaluation, texture, teeth and eyelashes", [this]()
		{
			It("Apply the evaluation settings to the state in place", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				// Every other setter row checks a second channel. This one only read the getters back, so the
				// evaluated geometry is captured first to catch a setter that stores a value evaluation ignores.
				const TArray<FVector3f> GeometryBefore = FaceState->Evaluate().Vertices;
				TestTrue(TEXT("The state evaluates to vertices"), GeometryBefore.Num() > 0);

				FMetaHumanSkelMeshToolFaceEvaluationSettings Settings;
				Settings.GlobalDelta = 0.35f;
				Settings.HighFrequencyDelta = 0.45f;
				Settings.HeadScale = 1.15f;
				StateOps::ApplyFaceEvaluationSettings(*FaceState, Settings);

				const FMetaHumanCharacterIdentity::FSettings Applied = FaceState->GetSettings();
				TestEqual(TEXT("Vertex delta scale"), Applied.GlobalVertexDeltaScale(), 0.35f);
				TestEqual(TEXT("High frequency scale"), Applied.GlobalHighFrequencyScale(), 0.45f);
				TestEqual(TEXT("Head scale"), FaceState->GetFaceScale(), 1.15f);

				float SettingsDelta = 0.0f;
				const bool bSettingsChangedTheGeometry = SkelMeshToolTest::VerticesDiffer(GeometryBefore, FaceState->Evaluate().Vertices, 0.0f, SettingsDelta);
				AddInfo(FString::Printf(TEXT("Applying the evaluation settings moved the evaluated face by up to %f cm."), SettingsDelta));
				TestTrue(TEXT("The settings reach the evaluation, not just the getters"), bSettingsChangedTheGeometry);
			});

			It("Override the buffer-supplied vertex delta scale", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				// Hydration lets the buffer win the vertex delta scale, so the only way to change it is to apply
				// the settings after hydrating. That is the same order the session setup uses.
				UMetaHumanSkeletalMeshEditTool::FEditState EditState;
				if (!SkelMeshToolTest::MakeArchetypeEditState(EditState))
				{
					AddError(TEXT("Failed to build the archetype edit state"));
					return;
				}

				TSharedPtr<FFaceState> HydratedFace;
				TSharedPtr<FBodyState> HydratedBody;
				if (!StateOps::HydrateStates(EditState, *SharedModels, HydratedFace, HydratedBody))
				{
					AddError(TEXT("HydrateStates failed on archetype data"));
					return;
				}

				const float HydratedVertexDeltaScale = HydratedFace->GetSettings().GlobalVertexDeltaScale();
				FMetaHumanSkelMeshToolFaceEvaluationSettings AfterHydration;
				AfterHydration.GlobalDelta = FMath::IsNearlyEqual(HydratedVertexDeltaScale, 0.35f) ? 0.65f : 0.35f;
				AfterHydration.HighFrequencyDelta = 0.45f;
				AfterHydration.HeadScale = 1.15f;
				StateOps::ApplyFaceEvaluationSettings(*HydratedFace, AfterHydration);

				TestEqual(TEXT("Applying the settings after hydration overrides the value the buffer supplied"),
					HydratedFace->GetSettings().GlobalVertexDeltaScale(), AfterHydration.GlobalDelta);
			});

			It("Set and clear the eyelashes variant", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				const int32 EyelashesVariantCount = FaceState->GetVariantsCount(TEXT("eyelashes"));
				AddInfo(FString::Printf(TEXT("Model reports %i eyelashes variants."), EyelashesVariantCount));
				if (EyelashesVariantCount <= 0)
				{
					SkelMeshToolTest::SkipRow(*this, TEXT("the model exposes no eyelashes variants"));
					return;
				}

				// Variant weights are not part of the serialized state; the asset re-applies them each session.
				// The effect is therefore observed in the evaluated geometry, and the serialized bytes must
				// stay identical. "Cleared" only matches the archetype's own shape if the archetype selects
				// no eyelashes variant.
				const TArray<FVector3f> Untouched = FaceState->Evaluate().Vertices;
				StateOps::SetEyelashesVariant(*FaceState, INDEX_NONE);
				const TArray<FVector3f> Cleared = FaceState->Evaluate().Vertices;
				TestTrue(TEXT("The archetype selects no eyelashes variant"),
					SkelMeshToolTest::CompareVertices(Untouched, Cleared, 0.0f));
				const FSharedBuffer ClearedBytes = SkelMeshToolTest::SerializeFaceState(*FaceState);

				StateOps::SetEyelashesVariant(*FaceState, 0);
				const TArray<FVector3f> WithVariant = FaceState->Evaluate().Vertices;

				TestTrue(TEXT("Selecting a variant does not change the serialized state"),
					SkelMeshToolTest::AreBuffersEqual(ClearedBytes, SkelMeshToolTest::SerializeFaceState(*FaceState)));

				float VariantDelta = 0.0f;
				const bool bVariantHadAnEffect = SkelMeshToolTest::VerticesDiffer(Cleared, WithVariant, 0.0f, VariantDelta);
				AddInfo(FString::Printf(TEXT("Selecting eyelashes variant 0 moved vertices by up to %f cm."), VariantDelta));
				TestTrue(TEXT("Selecting a variant changes the evaluated geometry"), bVariantHadAnEffect);

				// INDEX_NONE means "no variant": all weights zero, so the geometry returns to the cleared shape.
				StateOps::SetEyelashesVariant(*FaceState, INDEX_NONE);
				TestTrue(TEXT("Clearing the variant restores the cleared geometry"),
					SkelMeshToolTest::CompareVertices(Cleared, FaceState->Evaluate().Vertices, 0.0f));
			});

			It("Treat an out-of-range eyelashes index as a clear", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				const int32 EyelashesVariantCount = FaceState->GetVariantsCount(TEXT("eyelashes"));
				if (EyelashesVariantCount <= 0)
				{
					SkelMeshToolTest::SkipRow(*this, TEXT("the model exposes no eyelashes variants"));
					return;
				}

				// Previous behavior: the index is bounds-checked, and anything outside the range leaves
				// every weight at zero. This swallow is intentional, so it is pinned here.
				TSharedPtr<FFaceState> ClearedState = SkelMeshToolTest::MakeArchetypeFaceState();
				if (!ClearedState.IsValid())
				{
					AddError(TEXT("Failed to create the cleared eyelashes face state"));
					return;
				}
				StateOps::SetEyelashesVariant(*ClearedState, INDEX_NONE);
				const TArray<FVector3f> ClearedVertices = ClearedState->Evaluate().Vertices;
				const FSharedBuffer ClearedBytes = SkelMeshToolTest::SerializeFaceState(*ClearedState);

				// The highest in-range index is the boundary the guard sits one step above, and it must not
				// behave like a clear. Otherwise the out-of-range cases below would be indistinguishable from
				// valid ones.
				{
					TSharedPtr<FFaceState> HighestInRange = SkelMeshToolTest::MakeArchetypeFaceState();
					if (!HighestInRange.IsValid())
					{
						AddError(TEXT("Failed to create the highest in-range eyelashes face state"));
						return;
					}
					StateOps::SetEyelashesVariant(*HighestInRange, EyelashesVariantCount - 1);
					float HighestDelta = 0.0f;
					const bool bHighestDiffers = SkelMeshToolTest::VerticesDiffer(ClearedVertices, HighestInRange->Evaluate().Vertices, 0.0f, HighestDelta);
					TestTrue(FString::Printf(TEXT("The highest in-range index %i is applied rather than cleared (max %f cm)"), EyelashesVariantCount - 1, HighestDelta), bHighestDiffers);
				}

				for (int32 OutOfRangeIndex : { EyelashesVariantCount, EyelashesVariantCount + 5, -7 })
				{
					TSharedPtr<FFaceState> Probe = SkelMeshToolTest::MakeArchetypeFaceState();
					if (!Probe.IsValid())
					{
						AddError(FString::Printf(TEXT("Failed to create the eyelashes face state for out-of-range index %i"), OutOfRangeIndex));
						return;
					}
					StateOps::SetEyelashesVariant(*Probe, OutOfRangeIndex);
					TestTrue(FString::Printf(TEXT("Index %i behaves like a clear (geometry)"), OutOfRangeIndex),
						SkelMeshToolTest::CompareVertices(ClearedVertices, Probe->Evaluate().Vertices, 0.0f));
					TestTrue(FString::Printf(TEXT("Index %i behaves like a clear (serialized)"), OutOfRangeIndex),
						SkelMeshToolTest::AreBuffersEqual(ClearedBytes, SkelMeshToolTest::SerializeFaceState(*Probe)));
				}
			});

			It("Set the teeth expression activations from the show flag", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> Shown = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FFaceState> Hidden = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!Shown.IsValid() || !Hidden.IsValid())
				{
					return;
				}

				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams ShowParams;
				ShowParams.bShowTeethExpression = true;
				ShowParams.JawOpen = 0.5f;

				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams HideParams;
				HideParams.bShowTeethExpression = false;
				HideParams.JawOpen = 0.5f;   // ignored while hidden

				StateOps::SetTeethExpressionActivations(*Shown, ShowParams);
				StateOps::SetTeethExpressionActivations(*Hidden, HideParams);

				// Expression activations drive evaluation, not the serialized state. The comparison is against
				// a pristine state rather than each other, since two states changed identically would also match.
				TSharedPtr<FFaceState> Pristine = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!Pristine.IsValid())
				{
					return;
				}
				const FSharedBuffer PristineBytes = SkelMeshToolTest::SerializeFaceState(*Pristine);
				TestTrue(TEXT("Showing the expression does not change the serialized state"),
					SkelMeshToolTest::AreBuffersEqual(PristineBytes, SkelMeshToolTest::SerializeFaceState(*Shown)));
				TestTrue(TEXT("Hiding the expression does not change the serialized state"),
					SkelMeshToolTest::AreBuffersEqual(PristineBytes, SkelMeshToolTest::SerializeFaceState(*Hidden)));

				float ShownVsHidden = 0.0f;
				const bool bShowingDiffersFromHiding = SkelMeshToolTest::VerticesDiffer(Shown->Evaluate().Vertices, Hidden->Evaluate().Vertices, 0.0f, ShownVsHidden);
				AddInfo(FString::Printf(TEXT("Showing vs hiding the teeth expression moved vertices by up to %f cm."), ShownVsHidden));
				TestTrue(TEXT("Showing the teeth expression differs from hiding it"), bShowingDiffersFromHiding);

				// The jaw-open value is only honored when the expression is shown.
				{
					TSharedPtr<FFaceState> OtherJaw = SkelMeshToolTest::MakeArchetypeFaceState();
					if (!OtherJaw.IsValid())
					{
						AddError(TEXT("Failed to create the alternate jaw-open face state"));
						return;
					}
					UMetaHumanSkeletalMeshEditTool::FTeethVariantParams OtherParams = ShowParams;
					OtherParams.JawOpen = 0.9f;
					StateOps::SetTeethExpressionActivations(*OtherJaw, OtherParams);
					TestTrue(TEXT("The jaw-open amount is plumbed through"),
						SkelMeshToolTest::VerticesDiffer(Shown->Evaluate().Vertices, OtherJaw->Evaluate().Vertices, 0.0f));
				}

				// ... and it is ignored while hidden.
				{
					TSharedPtr<FFaceState> HiddenOtherJaw = SkelMeshToolTest::MakeArchetypeFaceState();
					if (!HiddenOtherJaw.IsValid())
					{
						AddError(TEXT("Failed to create the hidden alternate jaw-open face state"));
						return;
					}
					UMetaHumanSkeletalMeshEditTool::FTeethVariantParams HiddenOtherParams = HideParams;
					HiddenOtherParams.JawOpen = 0.9f;
					StateOps::SetTeethExpressionActivations(*HiddenOtherJaw, HiddenOtherParams);
					TestTrue(TEXT("The jaw-open amount is ignored while the expression is hidden"),
						SkelMeshToolTest::CompareVertices(Hidden->Evaluate().Vertices, HiddenOtherJaw->Evaluate().Vertices, 0.0f));
				}
			});

			It("Encode the teeth variation and the signed option pairs", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> Probe = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!Probe.IsValid())
				{
					return;
				}

				const int32 TeethVariantCount = Probe->GetVariantsCount(TEXT("teeth"));
				AddInfo(FString::Printf(TEXT("Model reports %i teeth variants (%i are required for the full option table)."), TeethVariantCount, RequiredTeethVariantCount));
				if (TeethVariantCount < RequiredTeethVariantCount)
				{
					SkelMeshToolTest::SkipRow(*this, TEXT("this model cannot hold the full option table; a shorter table is covered separately below"));
					return;
				}

				// Variant weights live only in the evaluated state, so each probe returns geometry rather than bytes.
				auto ApplyTeeth = [this](const UMetaHumanSkeletalMeshEditTool::FTeethVariantParams& InParams) -> TArray<FVector3f>
				{
					TSharedPtr<FFaceState> State = SkelMeshToolTest::MakeArchetypeFaceState();
					if (!State.IsValid())
					{
						AddError(TEXT("Failed to create a teeth variant face state"));
						return {};
					}
					StateOps::SetTeethVariant(*State, InParams);
					return State->Evaluate().Vertices;
				};

				auto DiffersFrom = [](const TArray<FVector3f>& InLhs, const TArray<FVector3f>& InRhs) -> bool
				{
					// VerticesDiffer rather than !CompareVertices: a mis-sized array is not evidence of a change.
					return SkelMeshToolTest::VerticesDiffer(InLhs, InRhs, 0.0f);
				};

				// Second channel: none of these tables reach the serialized state, whatever they do to the geometry.
				auto ApplyTeethAndSerialize = [this](const UMetaHumanSkeletalMeshEditTool::FTeethVariantParams& InParams) -> FSharedBuffer
				{
					TSharedPtr<FFaceState> State = SkelMeshToolTest::MakeArchetypeFaceState();
					if (!State.IsValid())
					{
						AddError(TEXT("Failed to create a teeth serialization face state"));
						return {};
					}
					StateOps::SetTeethVariant(*State, InParams);
					return SkelMeshToolTest::SerializeFaceState(*State);
				};

				// Variation interpolates between neighboring teeth characters. 1.0 is the boundary where the
				// upper index is deliberately out of range and must not be written (previous behavior).
				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams Params;
				Params.Variation = 0.0f;
				const TArray<FVector3f> VariationLow = ApplyTeeth(Params);
				Params.Variation = 0.5f;
				const TArray<FVector3f> VariationMid = ApplyTeeth(Params);
				Params.Variation = 1.0f;
				const TArray<FVector3f> VariationHigh = ApplyTeeth(Params);

				TestTrue(TEXT("Variation 0.0 differs from 0.5"), DiffersFrom(VariationLow, VariationMid));
				TestTrue(TEXT("Variation 0.5 differs from 1.0"), DiffersFrom(VariationMid, VariationHigh));

				// Each signed property drives two opposing option weights, so +v and -v must differ from each
				// other and from the neutral table.
				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams Neutral;
				const TArray<FVector3f> NeutralGeometry = ApplyTeeth(Neutral);

				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams Longer;
				Longer.ToothLength = 0.5f;
				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams Shorter;
				Shorter.ToothLength = -0.5f;

				const TArray<FVector3f> LongerGeometry = ApplyTeeth(Longer);
				const TArray<FVector3f> ShorterGeometry = ApplyTeeth(Shorter);
				TestTrue(TEXT("Positive tooth length differs from neutral"), DiffersFrom(NeutralGeometry, LongerGeometry));
				TestTrue(TEXT("Negative tooth length differs from neutral"), DiffersFrom(NeutralGeometry, ShorterGeometry));
				TestTrue(TEXT("Positive and negative tooth length differ from each other"), DiffersFrom(LongerGeometry, ShorterGeometry));

				// Unsigned properties still have to reach the table.
				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams Worn;
				Worn.WornDown = 0.8f;
				TestTrue(TEXT("Worn-down weight is plumbed"), DiffersFrom(NeutralGeometry, ApplyTeeth(Worn)));

				// Characterized rather than pinned: an out-of-range Variation is silently dropped rather than
				// clamped (the computed character index falls outside the character block). The unsigned
				// options are written unclamped, unlike the signed pairs, which go through FMath::Clamp.
				{
					UMetaHumanSkeletalMeshEditTool::FTeethVariantParams AboveRange;
					AboveRange.Variation = 1.5f;
					UMetaHumanSkeletalMeshEditTool::FTeethVariantParams BelowRange;
					BelowRange.Variation = -0.5f;
					UMetaHumanSkeletalMeshEditTool::FTeethVariantParams UnclampedWeight;
					UnclampedWeight.WornDown = 5.0f;

					const bool bAboveRangeHadEffect = DiffersFrom(NeutralGeometry, ApplyTeeth(AboveRange));
					const bool bBelowRangeHadEffect = DiffersFrom(NeutralGeometry, ApplyTeeth(BelowRange));
					const bool bUnclampedWeightHadEffect = DiffersFrom(ApplyTeeth(Worn), ApplyTeeth(UnclampedWeight));
					AddInfo(FString::Printf(TEXT("Out-of-range teeth input: Variation 1.5 differs from neutral=%s; Variation -0.5 differs from neutral=%s; WornDown 5.0 differs from WornDown 0.8=%s."),
						bAboveRangeHadEffect ? TEXT("yes") : TEXT("no"),
						bBelowRangeHadEffect ? TEXT("yes") : TEXT("no"),
						bUnclampedWeightHadEffect ? TEXT("yes") : TEXT("no")));

					if (!bAboveRangeHadEffect || !bBelowRangeHadEffect)
					{
						AddWarning(TEXT("KNOWN GAP: SetTeethVariant silently ignores a Variation outside [0, 1]. The computed character index falls outside the character block, so no character weight is written and the caller gets the neutral blend with no error."));
					}
					if (bUnclampedWeightHadEffect)
					{
						AddWarning(TEXT("KNOWN GAP: the unsigned teeth options are written into the weight table without clamping, so a value above 1 reaches the model. The signed option pairs, in contrast, are clamped to [0, 1]."));
					}
				}

				// ... and none of it lands in the serialized state.
				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams Extreme;
				Extreme.Variation = 1.0f;
				Extreme.ToothLength = 1.0f;
				Extreme.WornDown = 1.0f;
				TestTrue(TEXT("Teeth variants do not change the serialized state"),
					SkelMeshToolTest::AreBuffersEqual(ApplyTeethAndSerialize(Neutral), ApplyTeethAndSerialize(Extreme)));
			});

			It("Refuse to write a teeth table the model cannot hold", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				// The option table needs RequiredTeethVariantCount entries (15 named options plus 8 characters).
				// The count comes from the model, so a shorter table must be rejected rather than overrun.
				const int32 TeethVariantCount = FaceState->GetVariantsCount(TEXT("teeth"));
				if (TeethVariantCount >= RequiredTeethVariantCount)
				{
					AddInfo(FString::Printf(TEXT("This model reports %i teeth variants, so the rejection guard cannot be exercised here. Asserting the sufficient-table path stays safe instead."), TeethVariantCount));

					UMetaHumanSkeletalMeshEditTool::FTeethVariantParams Params;
					Params.Variation = 1.0f;
					Params.ToothLength = 1.0f;
					Params.ToothSpacing = -1.0f;
					Params.Narrowness = 1.0f;
					const TArray<FVector3f> Before = FaceState->Evaluate().Vertices;
					const FSharedBuffer BeforeBytes = SkelMeshToolTest::SerializeFaceState(*FaceState);
					StateOps::SetTeethVariant(*FaceState, Params);
					TestTrue(TEXT("A full option table is written"), SkelMeshToolTest::VerticesDiffer(Before, FaceState->Evaluate().Vertices, 0.0f));
					TestTrue(TEXT("Writing the table does not touch the serialized state"),
						SkelMeshToolTest::AreBuffersEqual(BeforeBytes, SkelMeshToolTest::SerializeFaceState(*FaceState)));
					return;
				}

				AddExpectedError(TEXT("teeth variants but"), EAutomationExpectedErrorFlags::Contains, 1);

				const TArray<FVector3f> Before = FaceState->Evaluate().Vertices;
				const FSharedBuffer BeforeBytes = SkelMeshToolTest::SerializeFaceState(*FaceState);
				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams Params;
				Params.Variation = 0.5f;
				StateOps::SetTeethVariant(*FaceState, Params);
				TestTrue(TEXT("A model that cannot hold the table leaves the geometry untouched"),
					SkelMeshToolTest::CompareVertices(Before, FaceState->Evaluate().Vertices, 0.0f));
				TestTrue(TEXT("A model that cannot hold the table leaves the serialized state untouched"),
					SkelMeshToolTest::AreBuffersEqual(BeforeBytes, SkelMeshToolTest::SerializeFaceState(*FaceState)));
			});

			It("Apply the teeth activations and the variant table independently", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> Probe = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!Probe.IsValid())
				{
					return;
				}
				if (Probe->GetVariantsCount(TEXT("teeth")) < RequiredTeethVariantCount)
				{
					SkelMeshToolTest::SkipRow(*this, TEXT("the model cannot hold the full teeth option table"));
					return;
				}

				UMetaHumanSkeletalMeshEditTool::FTeethVariantParams Params;
				Params.bShowTeethExpression = true;
				Params.JawOpen = 0.4f;
				Params.Variation = 0.5f;
				Params.Overbite = 0.3f;

				// The composite applied these as one operation, activations first. StateOps splits them, so the
				// UCLASS now owns the order. This row asserts the order is not observable, so the UCLASS is free
				// to pick either.
				TSharedPtr<FFaceState> ActivationsFirst = SkelMeshToolTest::MakeArchetypeFaceState();
				StateOps::SetTeethExpressionActivations(*ActivationsFirst, Params);
				StateOps::SetTeethVariant(*ActivationsFirst, Params);

				TSharedPtr<FFaceState> VariantFirst = SkelMeshToolTest::MakeArchetypeFaceState();
				StateOps::SetTeethVariant(*VariantFirst, Params);
				StateOps::SetTeethExpressionActivations(*VariantFirst, Params);

				const TArray<FVector3f> ActivationsFirstGeometry = ActivationsFirst->Evaluate().Vertices;
				const TArray<FVector3f> VariantFirstGeometry = VariantFirst->Evaluate().Vertices;

				TSharedPtr<FFaceState> Pristine = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!Pristine.IsValid())
				{
					return;
				}
				const TArray<FVector3f> Untouched = Pristine->Evaluate().Vertices;
				const FSharedBuffer PristineBytes = SkelMeshToolTest::SerializeFaceState(*Pristine);

				TestTrue(TEXT("Both orders change the state"), SkelMeshToolTest::VerticesDiffer(Untouched, ActivationsFirstGeometry, 0.0f));

				TestTrue(TEXT("Applying the activations first does not change the serialized state"),
					SkelMeshToolTest::AreBuffersEqual(PristineBytes, SkelMeshToolTest::SerializeFaceState(*ActivationsFirst)));
				TestTrue(TEXT("Applying the variant first does not change the serialized state"),
					SkelMeshToolTest::AreBuffersEqual(PristineBytes, SkelMeshToolTest::SerializeFaceState(*VariantFirst)));

				float OrderDelta = 0.0f;
				const bool bOrdersAgree = SkelMeshToolTest::CompareVertices(ActivationsFirstGeometry, VariantFirstGeometry, 0.0f, OrderDelta);
				AddInfo(bOrdersAgree
					? TEXT("The two setters commute: activation and variant order is not observable in the state.")
					: TEXT("The two setters do not commute: the UCLASS must keep the legacy order (activations first)."));
				TestTrue(TEXT("The two setters commute"), bOrdersAgree);
			});

			It("Clamp the high-frequency texture index", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				const int32 VariantCount = FaceState->GetNumHighFrequencyVariants();
				if (VariantCount < 2)
				{
					SkelMeshToolTest::SkipRow(*this, TEXT("a single high-frequency variant cannot distinguish a clamp from a passthrough"));
					return;
				}

				// This entry point clamps into range, deliberately different from
				// hydration's straight passthrough.
				StateOps::SetHighFrequencyVariantFromTextureIndex(*FaceState, -5);
				TestEqual(TEXT("A negative index clamps to the first variant"), FaceState->GetHighFrequencyVariant(), 0);

				StateOps::SetHighFrequencyVariantFromTextureIndex(*FaceState, VariantCount + 9999);
				TestEqual(TEXT("An oversized index clamps to the last variant"), FaceState->GetHighFrequencyVariant(), VariantCount - 1);

				const int32 InRangeIndex = VariantCount / 2;
				StateOps::SetHighFrequencyVariantFromTextureIndex(*FaceState, InRangeIndex);
				TestEqual(TEXT("An in-range index is used as-is"), FaceState->GetHighFrequencyVariant(), InRangeIndex);
			});

			It("Record which face settings survive a serialize round-trip", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				// Characterization row: reports which settings survive the round-trip. Only the vertex delta
				// scale's survival is asserted, because hydration relies on the buffer winning that field.
				TSharedPtr<FFaceState> Pristine = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FFaceState> Source = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!Pristine.IsValid() || !Source.IsValid())
				{
					return;
				}

				const float DefaultVertexDeltaScale = Pristine->GetSettings().GlobalVertexDeltaScale();
				const float DefaultHighFrequencyScale = Pristine->GetSettings().GlobalHighFrequencyScale();
				const float DefaultFaceScale = Pristine->GetFaceScale();
				const int32 DefaultVariant = Pristine->GetHighFrequencyVariant();

				constexpr float WrittenVertexDeltaScale = 0.25f;
				constexpr float WrittenHighFrequencyScale = 0.5f;
				constexpr float WrittenFaceScale = 1.2f;
				if (Source->GetNumHighFrequencyVariants() < 2)
				{
					SkelMeshToolTest::SkipRow(*this, TEXT("a single high-frequency variant cannot be distinguished from the default"));
					return;
				}
				const int32 WrittenVariant = 1;

				{
					FMetaHumanCharacterIdentity::FSettings Settings = Source->GetSettings();
					Settings.SetGlobalVertexDeltaScale(WrittenVertexDeltaScale);
					Settings.SetGlobalHighFrequencyScale(WrittenHighFrequencyScale);
					Source->SetSettings(Settings);
				}
				Source->SetFaceScale(WrittenFaceScale);
				Source->SetHighFrequencyVariant(WrittenVariant);
				StateOps::SetEyelashesVariant(*Source, 0);

				const TArray<FVector3f> SourceGeometry = Source->Evaluate().Vertices;

				TSharedPtr<FFaceState> RoundTripped = SkelMeshToolTest::MakeArchetypeFaceState();
				if (!RoundTripped.IsValid() || !RoundTripped->Deserialize(SkelMeshToolTest::SerializeFaceState(*Source)))
				{
					AddError(TEXT("Failed to round-trip the face state"));
					return;
				}

				const FMetaHumanCharacterIdentity::FSettings Restored = RoundTripped->GetSettings();
				auto DescribeField = [](float InWritten, float InRestored, float InDefault) -> FString
				{
					const bool bSurvived = FMath::IsNearlyEqual(InRestored, InWritten);
					return FString::Printf(TEXT("wrote %f, got %f (archetype default %f) -> %s"),
						InWritten, InRestored, InDefault, bSurvived ? TEXT("survived") : TEXT("lost"));
				};

				AddInfo(FString::Printf(TEXT("Vertex delta scale: %s"), *DescribeField(WrittenVertexDeltaScale, Restored.GlobalVertexDeltaScale(), DefaultVertexDeltaScale)));
				AddInfo(FString::Printf(TEXT("High frequency scale: %s"), *DescribeField(WrittenHighFrequencyScale, Restored.GlobalHighFrequencyScale(), DefaultHighFrequencyScale)));
				AddInfo(FString::Printf(TEXT("Face scale: %s"), *DescribeField(WrittenFaceScale, RoundTripped->GetFaceScale(), DefaultFaceScale)));
				AddInfo(FString::Printf(TEXT("High frequency variant: wrote %i, got %i (archetype default %i)."), WrittenVariant, RoundTripped->GetHighFrequencyVariant(), DefaultVariant));

				// The vertex delta scale is the one field proven to round-trip, which is why the buffer wins it
				// at hydration time.
				TestEqual(TEXT("Vertex delta scale survives the round-trip"), Restored.GlobalVertexDeltaScale(), WrittenVertexDeltaScale);

				// The eyelashes variant does not serialize, so the restored state may not evaluate to the source
				// geometry. This is the mechanism behind every "does not change the serialized state" assertion
				// above. Reported rather than pinned: the serialization format owns what survives.
				float RoundTripDelta = 0.0f;
				SkelMeshToolTest::VerticesDiffer(SourceGeometry, RoundTripped->Evaluate().Vertices, 0.0f, RoundTripDelta);
				AddInfo(FString::Printf(TEXT("Evaluated geometry after the round-trip differs by up to %f cm."), RoundTripDelta));
			});
		});

		Describe("DNA transforms", [this]()
		{
			It("Write the body state into a copy of the base DNA", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}
				if (!SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no body archetype DNA reader"));
					return;
				}

				TSharedPtr<IDNAReader> BaseDna = SharedModels->BodyArchetypeDna;
				const int32 BaseJointCount = BaseDna->GetJointCount();
				const int32 BaseVertexCount = BaseDna->GetVertexPositionCount(0);
				const FVector BaseFirstJointRotation = BaseDna->GetNeutralJointRotation(0);
				const TArray<FVector3f> BaseVerticesBefore = SkelMeshToolTest::ReadDnaLod0Vertices(BaseDna);
				TestTrue(TEXT("The base reader exposes LOD0 vertices"), BaseVerticesBefore.Num() > 0);

				const FSharedBuffer StateBefore = SkelMeshToolTest::SerializeBodyState(*BodyState);
				TSharedPtr<IDNAReader> Result = StateOps::BodyStateToDna(*BodyState, BaseDna);

				TestTrue(TEXT("A DNA reader is produced"), Result.IsValid());
				if (!Result.IsValid())
				{
					return;
				}

				// The result is a new reader carrying the same topology as the base: a state write that changed
				// the joint or vertex counts would break every consumer downstream.
				TestTrue(TEXT("The result is not the base reader"), Result.Get() != BaseDna.Get());
				TestEqual(TEXT("Joint count is preserved"), (int32)Result->GetJointCount(), BaseJointCount);
				TestEqual(TEXT("LOD0 vertex count is preserved"), (int32)Result->GetVertexPositionCount(0), BaseVertexCount);

				// Neither input is modified: the base reader is shared with the caller, the state is const.
				TestEqual(TEXT("The base reader's joint rotation is untouched"), BaseDna->GetNeutralJointRotation(0), BaseFirstJointRotation);
				TestTrue(TEXT("The base reader's LOD0 vertices are untouched"),
					SkelMeshToolTest::CompareVertices(BaseVerticesBefore, SkelMeshToolTest::ReadDnaLod0Vertices(BaseDna), 0.0f));
				TestTrue(TEXT("The body state is untouched"), SkelMeshToolTest::AreBuffersEqual(StateBefore, SkelMeshToolTest::SerializeBodyState(*BodyState)));
			});

			It("Reflect the body state in the DNA it writes", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}
				if (!SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no body archetype DNA reader"));
					return;
				}

				// Reshape the state, then check the written DNA follows it. Otherwise a StateToDna that ignored
				// the state and returned a straight copy of the base would look correct here too.
				TSharedPtr<FBodyState> ReshapedState = SkelMeshToolTest::RequireDistinctPreset(*this, *BodyState);
				if (!ReshapedState.IsValid())
				{
					return;
				}

				TSharedPtr<IDNAReader> ArchetypeResult = StateOps::BodyStateToDna(*BodyState, SharedModels->BodyArchetypeDna);
				TSharedPtr<IDNAReader> ReshapedResult = StateOps::BodyStateToDna(*ReshapedState, SharedModels->BodyArchetypeDna);
				if (!ArchetypeResult.IsValid() || !ReshapedResult.IsValid())
				{
					AddError(TEXT("BodyStateToDna returned no reader"));
					return;
				}

				// The whole LOD is compared, not a prefix. A sample cannot tell a write that landed outside it
				// from one that never happened.
				const TArray<FVector3f> ArchetypeDnaVertices = SkelMeshToolTest::ReadDnaLod0Vertices(ArchetypeResult);
				const TArray<FVector3f> ReshapedDnaVertices = SkelMeshToolTest::ReadDnaLod0Vertices(ReshapedResult);
				TestTrue(TEXT("The written DNA exposes LOD0 vertices"), ArchetypeDnaVertices.Num() > 0);

				float WrittenDelta = 0.0f;
				const bool bWrittenDnaDiffers = SkelMeshToolTest::VerticesDiffer(ArchetypeDnaVertices, ReshapedDnaVertices, 0.0f, WrittenDelta);
				AddInfo(FString::Printf(TEXT("Reshaping the state moved the written DNA vertices by up to %f cm over %i vertices."), WrittenDelta, ArchetypeDnaVertices.Num()));
				TestTrue(TEXT("A different body state produces different DNA"), bWrittenDnaDiffers);
			});

			It("Pass the face DNA through unchanged unless there is a body to align to", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}
				if (!SharedModels->FaceArchetypeDna.IsValid() || !SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no face and/or body archetype DNA reader"));
					return;
				}

				TSharedPtr<IDNAReader> FaceDna = SharedModels->FaceArchetypeDna;
				TSharedPtr<IDNAReader> BodyDna = SharedModels->BodyArchetypeDna;

				// The incompatible-reference case below feeds body DNA in as the face reference, which trips
				// CheckDNACompatibility's joint-count warning before it reports the mismatch. Only the stable
				// part of the message is matched. The counts themselves are data, not part of the contract.
				AddExpectedMessagePlain(TEXT("Joint count mismatch"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences*/ 0);

				// Each early-out returns the caller's own reader rather than a copy, so pointer identity is the
				// assertion. The first two cases share one branch; a null reference and an incompatible
				// reference both fail CheckDNACompatibility. Only the third case exercises the "no body"
				// early-out separately.
				TestTrue(TEXT("A null reference DNA degrades to passthrough"),
					StateOps::AlignFaceDnaWithBody(*SharedModels, nullptr, *BodyState, *FaceState, FaceDna, BodyDna, false).Get() == FaceDna.Get());

				TestTrue(TEXT("An incompatible reference DNA degrades to passthrough"),
					StateOps::AlignFaceDnaWithBody(*SharedModels, BodyDna, *BodyState, *FaceState, FaceDna, BodyDna, false).Get() == FaceDna.Get());

				TestTrue(TEXT("No body DNA degrades to passthrough"),
					StateOps::AlignFaceDnaWithBody(*SharedModels, FaceDna, *BodyState, *FaceState, FaceDna, nullptr, false).Get() == FaceDna.Get());
			});

			It("Merge the body joints into a new face DNA when both are supplied", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}
				if (!SharedModels->FaceArchetypeDna.IsValid() || !SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no face and/or body archetype DNA reader"));
					return;
				}

				TSharedPtr<IDNAReader> FaceDna = SharedModels->FaceArchetypeDna;
				TSharedPtr<IDNAReader> BodyDna = SharedModels->BodyArchetypeDna;

				const FSharedBuffer FaceStateBefore = SkelMeshToolTest::SerializeFaceState(*FaceState);
				const FSharedBuffer BodyStateBefore = SkelMeshToolTest::SerializeBodyState(*BodyState);
				const int32 FaceJointCount = FaceDna->GetJointCount();
				const int32 FaceVertexCount = FaceDna->GetVertexPositionCount(0);

				TSharedPtr<IDNAReader> Merged = StateOps::AlignFaceDnaWithBody(*SharedModels, FaceDna, *BodyState, *FaceState, FaceDna, BodyDna, /*bInUpdateDescendentFaceJoints*/ false);

				TestTrue(TEXT("A merged reader is produced"), Merged.IsValid());
				if (!Merged.IsValid())
				{
					return;
				}

				// A merge must produce a new reader, keep the face topology, and leave both states alone.
				TestTrue(TEXT("The merged reader is not the input face DNA"), Merged.Get() != FaceDna.Get());

				// A new reader with the same counts would also be produced by a merge that copied nothing, so
				// the joint data itself is compared against the input face DNA.
				{
					const int32 ComparableJointCount = FMath::Min((int32)Merged->GetJointCount(), FaceJointCount);
					int32 DifferingJointCount = 0;
					for (int32 JointIndex = 0; JointIndex < ComparableJointCount; ++JointIndex)
					{
						if (!Merged->GetNeutralJointRotation(JointIndex).Equals(FaceDna->GetNeutralJointRotation(JointIndex), 1.0e-4))
						{
							++DifferingJointCount;
						}
					}
					float MergedVertexDelta = 0.0f;
					const bool bMergedVerticesDiffer = SkelMeshToolTest::VerticesDiffer(SkelMeshToolTest::ReadDnaLod0Vertices(FaceDna), SkelMeshToolTest::ReadDnaLod0Vertices(Merged), 0.0f, MergedVertexDelta);
					AddInfo(FString::Printf(TEXT("The merge changed %i of %i joint rotations; LOD0 vertices differ=%s (max %f cm)."),
						DifferingJointCount, ComparableJointCount, bMergedVerticesDiffer ? TEXT("yes") : TEXT("no"), MergedVertexDelta));

					TestTrue(FString::Printf(TEXT("The merge copied body joint data into the face DNA (%i of %i rotations changed)"), DifferingJointCount, ComparableJointCount),
						DifferingJointCount > 0);

					// Vertex counts are asserted first: VerticesDiffer reports false for a length mismatch too,
					// which would let a merge that dropped vertices read as "left alone".
					TestEqual(TEXT("The merge preserves the LOD0 vertex count"),
						SkelMeshToolTest::ReadDnaLod0Vertices(Merged).Num(), SkelMeshToolTest::ReadDnaLod0Vertices(FaceDna).Num());
					TestFalse(TEXT("The merge leaves the face vertex positions alone"), bMergedVerticesDiffer);

					// Still not covered: BuildMergedFaceDna also rewrites the skin weights, which no reader
					// accessor used here can observe.
				}

				TestEqual(TEXT("Face joint count is preserved"), (int32)Merged->GetJointCount(), FaceJointCount);
				TestEqual(TEXT("Face LOD0 vertex count is preserved"), (int32)Merged->GetVertexPositionCount(0), FaceVertexCount);
				TestTrue(TEXT("The face state is untouched"), SkelMeshToolTest::AreBuffersEqual(FaceStateBefore, SkelMeshToolTest::SerializeFaceState(*FaceState)));
				TestTrue(TEXT("The body state is untouched"), SkelMeshToolTest::AreBuffersEqual(BodyStateBefore, SkelMeshToolTest::SerializeBodyState(*BodyState)));
			});

			It("Plumb the descendant-joint flag through the merge", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}
				if (!SharedModels->FaceArchetypeDna.IsValid() || !SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no face and/or body archetype DNA reader"));
					return;
				}

				TSharedPtr<IDNAReader> FaceDna = SharedModels->FaceArchetypeDna;
				TSharedPtr<IDNAReader> BodyDna = SharedModels->BodyArchetypeDna;

				TSharedPtr<IDNAReader> WithoutDescendents = StateOps::BuildMergedFaceDna(*SharedModels, *BodyState, *FaceState, BodyDna, FaceDna, /*bInUpdateDescendentFaceJoints*/ false);
				TSharedPtr<IDNAReader> WithDescendents = StateOps::BuildMergedFaceDna(*SharedModels, *BodyState, *FaceState, BodyDna, FaceDna, /*bInUpdateDescendentFaceJoints*/ true);
				if (!WithoutDescendents.IsValid() || !WithDescendents.IsValid())
				{
					AddError(TEXT("BuildMergedFaceDna returned no reader"));
					return;
				}

				// The flag decides whether joints below the copied ones move in world space, so the two merges
				// must differ somewhere in the joint data.
				const int32 JointCount = FMath::Min((int32)WithoutDescendents->GetJointCount(), (int32)WithDescendents->GetJointCount());
				int32 DifferingJointCount = 0;
				for (int32 JointIndex = 0; JointIndex < JointCount; ++JointIndex)
				{
					if (!WithoutDescendents->GetNeutralJointRotation(JointIndex).Equals(WithDescendents->GetNeutralJointRotation(JointIndex), 1.0e-4))
					{
						++DifferingJointCount;
					}
				}

				AddInfo(FString::Printf(TEXT("%i of %i joint rotations differ between the two merges."), DifferingJointCount, JointCount));
				TestTrue(TEXT("The descendent-joint flag changes the merged joint data"), DifferingJointCount > 0);
			});
		});

		Describe("Fit and conform", [this]()
		{
			// Inputs below are built the same way that path builds them, so a valid target is a real one rather than invented numbers.
			// Not covered: StateOps::FitBodyToDna has no row. The solver's failure path is non-deterministic.
			// Also not covered: no row fits or conforms to a perturbed target. Every fit row below feeds a
			// state its own data, so the rows establish identity and rejection. They do not establish that
			// the solver moves a state towards a target that differs from it.

			It("Refuse to fit a face without a head mesh", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				AddExpectedError(TEXT("must contain a conformed head mesh"), EAutomationExpectedErrorFlags::Contains, 1);

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				// The head is the only mandatory part. Eyes and teeth are optional, so a map with only
				// optional parts must be rejected rather than solved against nothing.
				TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> TargetVertices;
				TargetVertices.Add(EHeadFitToTargetMeshes::Teeth, TArray<FVector3f>());

				const FSharedBuffer Before = SkelMeshToolTest::SerializeFaceState(*FaceState);
				FFitToTargetOptions Options;
				Options.AlignmentOptions = EAlignmentOptions::None;

				TestFalse(TEXT("A target without a head is rejected"), StateOps::FitFaceToTargetVertices(*FaceState, *SharedModels, TargetVertices, Options).IsValid());
				TestTrue(TEXT("The input state is untouched"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeFaceState(*FaceState)));
			});

			It("Refuse to fit a face to mis-sized target parts", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				AddExpectedError(TEXT("Target vertices for face part"), EAutomationExpectedErrorFlags::Contains, 2);

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				const int32 HeadVertexCount = StateOps::GetNumFaceLOD0MeshVertices(*SharedModels, EHeadFitToTargetMeshes::Head);
				if (HeadVertexCount <= 1)
				{
					AddError(TEXT("Face model reported no head vertices"));
					return;
				}

				FFitToTargetOptions Options;
				Options.AlignmentOptions = EAlignmentOptions::None;
				const FSharedBuffer Before = SkelMeshToolTest::SerializeFaceState(*FaceState);

				// An empty head array and a short one are both rejected before the solver runs: the solver
				// itself cannot report a mis-sized target, so a wrong count would otherwise yield a bogus fit.
				{
					TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> EmptyHead;
					EmptyHead.Add(EHeadFitToTargetMeshes::Head, TArray<FVector3f>());
					TestFalse(TEXT("An empty head target is rejected"), StateOps::FitFaceToTargetVertices(*FaceState, *SharedModels, EmptyHead, Options).IsValid());
				}
				{
					TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> ShortHead;
					TArray<FVector3f>& Vertices = ShortHead.Add(EHeadFitToTargetMeshes::Head);
					Vertices.SetNumZeroed(HeadVertexCount - 1);
					TestFalse(TEXT("A short head target is rejected"), StateOps::FitFaceToTargetVertices(*FaceState, *SharedModels, ShortHead, Options).IsValid());
				}

				TestTrue(TEXT("The input state is untouched by either rejection"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeFaceState(*FaceState)));
			});

			It("Fit a face to its own parts without moving it", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}

				// Self-consistency rather than a reconstructed expectation: harvest the state's own part
				// vertices and fit to them. A correct solver returns a state that evaluates to the same shape.
				const TArray<FVector3f> EvaluatedVertices = FaceState->Evaluate().Vertices;

				TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> TargetVertices;
				for (const TPair<EHeadFitToTargetMeshes, int32>& Part : SkelMeshToolTest::GetHeadPartDnaMeshIndices())
				{
					const int32 VertexCount = StateOps::GetNumFaceLOD0MeshVertices(*SharedModels, Part.Key);
					if (VertexCount <= 0)
					{
						AddError(FString::Printf(TEXT("Face model reported no vertices for part %i"), (int32)Part.Key));
						return;
					}
					TargetVertices.Add(Part.Key, SkelMeshToolTest::HarvestFacePartVertices(*FaceState, EvaluatedVertices, Part.Value, VertexCount));
				}

				FFitToTargetOptions Options;
				Options.AlignmentOptions = EAlignmentOptions::None;
				const FSharedBuffer Before = SkelMeshToolTest::SerializeFaceState(*FaceState);

				TSharedPtr<FFaceState> Fitted = StateOps::FitFaceToTargetVertices(*FaceState, *SharedModels, TargetVertices, Options);
				TestTrue(TEXT("Fitting to its own parts succeeds"), Fitted.IsValid());
				if (!Fitted.IsValid())
				{
					return;
				}

				TestTrue(TEXT("The input state is untouched"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeFaceState(*FaceState)));
				TestTrue(TEXT("The fitted state is a distinct object"), Fitted.Get() != FaceState.Get());

				// This row cannot tell a correct self-fit from a solver that returned the input untouched.
				// That needs a perturbed target, which no row here supplies.
				const TArray<FVector3f> FittedVertices = Fitted->Evaluate().Vertices;
				TestEqual(TEXT("The fitted state evaluates to the same number of vertices"), FittedVertices.Num(), EvaluatedVertices.Num());

				float FittedDelta = 0.0f;
				const bool bStayedClose = SkelMeshToolTest::CompareVertices(EvaluatedVertices, FittedVertices, 1.0f, FittedDelta);
				TestTrue(FString::Printf(TEXT("A self-fit stays close to the original shape (max %f cm)"), FittedDelta), bStayedClose);
			});

			It("Fit a face to its archetype DNA", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}
				if (!SharedModels->FaceArchetypeDna.IsValid() || !SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no face and/or body archetype DNA reader"));
					return;
				}

				// Only the happy path is asserted. Feeding the wrong DNA type was tried and removed: the
				// solver's failure path is non-deterministic. It diverges and reverts to prior, and identical
				// runs can return success or failure. Any assertion on it is flaky.
				FFitToTargetOptions Options;
				Options.AlignmentOptions = EAlignmentOptions::None;
				const FSharedBuffer Before = SkelMeshToolTest::SerializeFaceState(*FaceState);

				TSharedPtr<FFaceState> Fitted = StateOps::FitFaceToDna(*FaceState, SharedModels->FaceArchetypeDna.ToSharedRef(), Options, /*bInResetNeckRegion*/ false);
				TestTrue(TEXT("Fitting to the face archetype DNA succeeds"), Fitted.IsValid());
				TestTrue(TEXT("The input state is untouched"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeFaceState(*FaceState)));
				if (Fitted.IsValid())
				{
					TestTrue(TEXT("The fitted state is a distinct object"), Fitted.Get() != FaceState.Get());
					TestTrue(TEXT("The fitted state evaluates"), Fitted->Evaluate().Vertices.Num() > 0);

					// Fitting the archetype state to the archetype's own DNA is near-identity (0.019 cm
					// measured), so the tolerance below is generous but still tighter than any real shape change.
					float ArchetypeFitDelta = 0.0f;
					const bool bStayedAtTheArchetype = SkelMeshToolTest::CompareVertices(FaceState->Evaluate().Vertices, Fitted->Evaluate().Vertices, 0.5f, ArchetypeFitDelta);
					TestTrue(FString::Printf(TEXT("Fitting to its own archetype DNA is near-identity (max %f cm)"), ArchetypeFitDelta), bStayedAtTheArchetype);
				}
			});

			It("Reset the neck region only when asked", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				if (!FaceState.IsValid())
				{
					return;
				}
				if (!SharedModels->FaceArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no face archetype DNA reader"));
					return;
				}

				FFitToTargetOptions Options;
				Options.AlignmentOptions = EAlignmentOptions::None;

				TSharedPtr<FFaceState> Kept = StateOps::FitFaceToDna(*FaceState, SharedModels->FaceArchetypeDna.ToSharedRef(), Options, /*bInResetNeckRegion*/ false);
				TSharedPtr<FFaceState> Reset = StateOps::FitFaceToDna(*FaceState, SharedModels->FaceArchetypeDna.ToSharedRef(), Options, /*bInResetNeckRegion*/ true);
				if (!Kept.IsValid() || !Reset.IsValid())
				{
					AddError(TEXT("FitFaceToDna returned no state"));
					return;
				}

				float NeckDelta = 0.0f;
				const bool bNeckResetChangedTheFit = SkelMeshToolTest::VerticesDiffer(Kept->Evaluate().Vertices, Reset->Evaluate().Vertices, 0.0f, NeckDelta);
				AddInfo(FString::Printf(TEXT("Resetting the neck region moved the evaluated face by up to %f cm."), NeckDelta));
				TestTrue(TEXT("The neck-reset flag changes the fitted state"), bNeckResetChangedTheFit);
			});

			It("Conform a body to a DNA-derived target", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}
				if (!SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no body archetype DNA reader"));
					return;
				}

				// Built exactly as ParametricFitToDnaBody builds it, so the vertex count and space are real.
				TArray<FVector3f> TargetVertices;
				if (StateOps::GetMeshForBodyConformingFromDna(*SharedModels, SharedModels->BodyArchetypeDna.ToSharedRef(), nullptr, TargetVertices) != UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success)
				{
					AddError(TEXT("Failed to extract a conforming target from the body archetype DNA"));
					return;
				}

				TArray<FVector3f> JointTranslations;
				TArray<FVector3f> JointRotations;
				if (StateOps::GetJointsForBodyConformingFromDna(*SharedModels, SharedModels->BodyArchetypeDna.ToSharedRef(), JointTranslations, JointRotations) != UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success)
				{
					AddError(TEXT("Failed to extract conforming joints from the body archetype DNA"));
					return;
				}

				const FSharedBuffer Before = SkelMeshToolTest::SerializeBodyState(*BodyState);
				TSharedPtr<FBodyState> Conformed = StateOps::ConformBodyState(*BodyState, TargetVertices, JointRotations, /*bInRepose*/ true, /*bInEstimateJointsFromMesh*/ false);

				TestTrue(TEXT("Conforming to the archetype target succeeds"), Conformed.IsValid());
				TestTrue(TEXT("The input state is untouched"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeBodyState(*BodyState)));
				if (Conformed.IsValid())
				{
					TestTrue(TEXT("The conformed state is a distinct object"), Conformed.Get() != BodyState.Get());
					TestTrue(TEXT("The conformed state evaluates"), Conformed->GetVerticesAndVertexNormals().Vertices.Num() > 0);

					// The target, the archetype DNA's vertices, is 13.7 cm from the archetype state's own body.
					// A conform that returned the input unchanged is therefore distinguishable from one that ran.
					const bool bConformChangedTheBody = SkelMeshToolTest::VerticesDiffer(BodyState->GetVerticesAndVertexNormals().Vertices, Conformed->GetVerticesAndVertexNormals().Vertices, 0.0f);
					TestTrue(TEXT("The conform moved the body towards the target"), bConformChangedTheBody);
				}
			});

			It("Reject an empty conform target", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				AddExpectedError(TEXT("no target vertices supplied"), EAutomationExpectedErrorFlags::Contains, 1);

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				const FSharedBuffer Before = SkelMeshToolTest::SerializeBodyState(*BodyState);
				TestFalse(TEXT("An empty target is rejected"), StateOps::ConformBodyState(*BodyState, TArray<FVector3f>(), TArray<FVector3f>(), true, false).IsValid());
				TestTrue(TEXT("The input state is untouched"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeBodyState(*BodyState)));
			});

			It("Set body joints from a DNA-derived pose", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}
				if (!SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no body archetype DNA reader"));
					return;
				}

				TArray<FVector3f> JointTranslations;
				TArray<FVector3f> JointRotations;
				if (StateOps::GetJointsForBodyConformingFromDna(*SharedModels, SharedModels->BodyArchetypeDna.ToSharedRef(), JointTranslations, JointRotations) != UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success)
				{
					AddError(TEXT("Failed to extract conforming joints from the body archetype DNA"));
					return;
				}

				const FSharedBuffer Before = SkelMeshToolTest::SerializeBodyState(*BodyState);
				TSharedPtr<FBodyState> Posed = StateOps::SetBodyJointsState(*BodyState, JointTranslations, JointRotations, /*bInImportHelperJoints*/ true);

				TestTrue(TEXT("Setting joints from the archetype pose succeeds"), Posed.IsValid());
				TestTrue(TEXT("The input state is untouched"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeBodyState(*BodyState)));
				if (Posed.IsValid())
				{
					TestTrue(TEXT("The posed state is a distinct object"), Posed.Get() != BodyState.Get());
				}
			});

			It("Reject empty or mismatched joint arrays", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				AddExpectedError(TEXT("Cannot set body joints"), EAutomationExpectedErrorFlags::Contains, 2);

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				// Translations and rotations are parallel per-joint arrays. A length mismatch means one of
				// them is wrong, and the composite relied on this failing rather than half-applying.
				TArray<FVector3f> ThreeEntries;
				ThreeEntries.SetNumZeroed(3);
				TArray<FVector3f> TwoEntries;
				TwoEntries.SetNumZeroed(2);

				const FSharedBuffer Before = SkelMeshToolTest::SerializeBodyState(*BodyState);
				TestFalse(TEXT("Empty joint arrays are rejected"), StateOps::SetBodyJointsState(*BodyState, TArray<FVector3f>(), TArray<FVector3f>(), true).IsValid());
				TestFalse(TEXT("Mismatched joint arrays are rejected"), StateOps::SetBodyJointsState(*BodyState, ThreeEntries, TwoEntries, true).IsValid());
				TestTrue(TEXT("The input state is untouched"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeBodyState(*BodyState)));
			});

			It("Set a body mesh from a DNA-derived target", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}
				if (!SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no body archetype DNA reader"));
					return;
				}

				TArray<FVector3f> TargetVertices;
				if (StateOps::GetMeshForBodyConformingFromDna(*SharedModels, SharedModels->BodyArchetypeDna.ToSharedRef(), nullptr, TargetVertices) != UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success)
				{
					AddError(TEXT("Failed to extract a conforming target from the body archetype DNA"));
					return;
				}

				const FSharedBuffer Before = SkelMeshToolTest::SerializeBodyState(*BodyState);
				TSharedPtr<FBodyState> WithMesh = StateOps::SetBodyMeshState(*BodyState, TargetVertices, /*bInRepositionHelperJoints*/ false);
				TestTrue(TEXT("Setting a DNA-derived mesh succeeds"), WithMesh.IsValid());
				if (WithMesh.IsValid())
				{
					// The DNA's vertices differ from the state's evaluated body (11.8 cm measured), so a
					// SetMesh that silently did nothing is distinguishable from one that took.
					const bool bMeshWriteLanded = SkelMeshToolTest::VerticesDiffer(BodyState->GetVerticesAndVertexNormals().Vertices, WithMesh->GetVerticesAndVertexNormals().Vertices, 0.0f);
					TestTrue(TEXT("The mesh write reached the state"), bMeshWriteLanded);
				}

				TestTrue(TEXT("The input state is untouched"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeBodyState(*BodyState)));
			});

			It("Reject an empty body mesh", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				AddExpectedError(TEXT("Cannot set body mesh"), EAutomationExpectedErrorFlags::Contains, 1);

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				const FSharedBuffer Before = SkelMeshToolTest::SerializeBodyState(*BodyState);
				TestFalse(TEXT("An empty mesh is rejected"), StateOps::SetBodyMeshState(*BodyState, TArray<FVector3f>(), false).IsValid());
				TestTrue(TEXT("The input state is untouched"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeBodyState(*BodyState)));
			});

			It("Restore a posed body state from a buffer", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				// SetToTargetPosedState hands over a serialized body state and expects the restored copy to
				// evaluate its pose.
				const FSharedBuffer PosedBuffer = SkelMeshToolTest::SerializeBodyState(*BodyState);
				TestTrue(TEXT("The posed buffer was produced"), PosedBuffer.GetSize() > 0);

				TSharedPtr<FBodyState> Restored = StateOps::DeserializePosedBodyState(*BodyState, PosedBuffer);
				TestTrue(TEXT("A valid buffer restores a state"), Restored.IsValid());
				if (Restored.IsValid())
				{
					TestTrue(TEXT("The restored state is a distinct object"), Restored.Get() != BodyState.Get());
					TestTrue(TEXT("The restored state evaluates"), Restored->GetVerticesAndVertexNormals().Vertices.Num() > 0);
				}
				TestTrue(TEXT("The base state still serializes to the buffer that was handed over"),
					SkelMeshToolTest::AreBuffersEqual(PosedBuffer, SkelMeshToolTest::SerializeBodyState(*BodyState)));
			});

			It("Reject an empty posed-state buffer and characterize a corrupt one", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!BodyState.IsValid())
				{
					return;
				}

				TestFalse(TEXT("An empty buffer is rejected"), StateOps::DeserializePosedBodyState(*BodyState, FSharedBuffer()).IsValid());

				// A corrupt buffer is a different story: the decoder detects and logs the problem, but
				// FBodyState::Deserialize still reports success, so this core cannot tell a corrupt buffer
				// from a good one. This row characterizes the behavior and flags it for the CoreTechLib
				// owners; it does not pin it as correct.
				AddExpectedError(TEXT("stream does not contain a MHC body state"), EAutomationExpectedErrorFlags::Contains, -1);
				AddExpectedError(TEXT("is not supported"), EAutomationExpectedErrorFlags::Contains, -1);

				TArray<uint8> Garbage;
				Garbage.SetNumZeroed(64);
				for (int32 Index = 0; Index < Garbage.Num(); ++Index)
				{
					Garbage[Index] = static_cast<uint8>(Index * 7 + 13);
				}

				TSharedPtr<FBodyState> FromGarbage = StateOps::DeserializePosedBodyState(*BodyState, FSharedBuffer::Clone(Garbage.GetData(), Garbage.Num()));
				if (FromGarbage.IsValid())
				{
					AddWarning(TEXT("KNOWN GAP: a corrupt posed-state buffer was accepted even though the decoder logged that the stream is not an MHC body state. FBodyState::Deserialize returns true regardless, so callers cannot detect it."));
				}
				else
				{
					AddInfo(TEXT("A corrupt posed-state buffer was rejected; FBodyState::Deserialize now reports decode failures."));
				}
			});

			It("Fit a face from body vertices and reject an empty target", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				AddExpectedError(TEXT("no body vertices supplied"), EAutomationExpectedErrorFlags::Contains, 1);

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}

				const FSharedBuffer Before = SkelMeshToolTest::SerializeFaceState(*FaceState);

				TestFalse(TEXT("An empty body target is rejected"), StateOps::FitFaceFromBodyVertices(*FaceState, TArray<FVector3f>()).IsValid());

				TSharedPtr<FFaceState> Fitted = StateOps::FitFaceFromBodyVertices(*FaceState, BodyState->GetVerticesAndVertexNormals().Vertices);
				TestTrue(TEXT("Fitting from the body's own vertices succeeds"), Fitted.IsValid());
				if (Fitted.IsValid())
				{
					TestTrue(TEXT("The fitted state is a distinct object"), Fitted.Get() != FaceState.Get());

					// Driving the face from the body's vertices moves it (12.3 cm measured), so success plus a
					// distinct object alone would not distinguish a fit that did nothing.
					const bool bFitChangedTheFace = SkelMeshToolTest::VerticesDiffer(FaceState->Evaluate().Vertices, Fitted->Evaluate().Vertices, 0.0f);
					TestTrue(TEXT("Fitting from body vertices changes the face"), bFitChangedTheFace);
				}
				TestTrue(TEXT("The input face state is untouched"), SkelMeshToolTest::AreBuffersEqual(Before, SkelMeshToolTest::SerializeFaceState(*FaceState)));
			});
		});

		Describe("Face from body", [this]()
		{
			It("Return a new face state and leave both inputs alone", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}

				const FSharedBuffer FaceBefore = SkelMeshToolTest::SerializeFaceState(*FaceState);
				const FSharedBuffer BodyBefore = SkelMeshToolTest::SerializeBodyState(*BodyState);
				const TArray<FVector3f> BodyGeometryBefore = BodyState->GetVerticesAndVertexNormals().Vertices;

				TSharedRef<FFaceState> Result = StateOps::FaceFromBodyCore(*FaceState, *BodyState);

				// The UCLASS sets this result as the live state, so it must be a separate object and
				// neither input may have been used as scratch space.
				TestTrue(TEXT("The result is a distinct object"), &Result.Get() != FaceState.Get());
				TestTrue(TEXT("The face input is untouched"), SkelMeshToolTest::AreBuffersEqual(FaceBefore, SkelMeshToolTest::SerializeFaceState(*FaceState)));
				TestTrue(TEXT("The body input is untouched"), SkelMeshToolTest::AreBuffersEqual(BodyBefore, SkelMeshToolTest::SerializeBodyState(*BodyState)));

				TestTrue(TEXT("The body input's geometry is untouched"),
					SkelMeshToolTest::CompareVertices(BodyGeometryBefore, BodyState->GetVerticesAndVertexNormals().Vertices, 0.0f));
				TestTrue(TEXT("The result evaluates"), Result->Evaluate().Vertices.Num() > 0);

				// The core copies the body's joints, vertices, and normals into the returned face, so the
				// result must differ from the input face on both channels.
				float ResultDelta = 0.0f;
				const bool bResultDiffersFromInput = SkelMeshToolTest::VerticesDiffer(FaceState->Evaluate().Vertices, Result->Evaluate().Vertices, 0.0f, ResultDelta);
				const bool bResultBytesDiffer = SkelMeshToolTest::BuffersDiffer(FaceBefore, SkelMeshToolTest::SerializeFaceState(Result.Get()));
				AddInfo(FString::Printf(TEXT("The derived face differs from the input face by up to %f cm; serialized bytes differ=%s."),
					ResultDelta, bResultBytesDiffer ? TEXT("yes") : TEXT("no")));
				TestTrue(TEXT("The derived face differs from the input face"), bResultDiffersFromInput);
				TestTrue(TEXT("The derived face differs from the input face in the serialized state too"), bResultBytesDiffer);
			});

			It("Drive the face from whichever body it is given", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> ArchetypeBody = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !ArchetypeBody.IsValid())
				{
					return;
				}

				TSharedPtr<FBodyState> ReshapedBody = SkelMeshToolTest::RequireDistinctPreset(*this, *ArchetypeBody);
				if (!ReshapedBody.IsValid())
				{
					return;
				}

				// Same face, two different bodies: the results must differ, or the body is not driving
				// the face.
				TSharedRef<FFaceState> FromArchetype = StateOps::FaceFromBodyCore(*FaceState, *ArchetypeBody);
				TSharedRef<FFaceState> FromReshaped = StateOps::FaceFromBodyCore(*FaceState, *ReshapedBody);

				float FaceDelta = 0.0f;
				const bool bFacesDiffer = SkelMeshToolTest::VerticesDiffer(FromArchetype->Evaluate().Vertices, FromReshaped->Evaluate().Vertices, 0.0f, FaceDelta);
				AddInfo(FString::Printf(TEXT("Changing the body moved the derived face by up to %f cm."), FaceDelta));
				TestTrue(TEXT("A different body produces a different face"), bFacesDiffer);
			});

			It("Repeatable for the same body", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}

				// Body edits call this on every drag step, so repeated calls from the same pair must not accumulate.
				TSharedRef<FFaceState> First = StateOps::FaceFromBodyCore(*FaceState, *BodyState);
				TSharedRef<FFaceState> Second = StateOps::FaceFromBodyCore(*FaceState, *BodyState);

				TestTrue(TEXT("Repeated calls agree"), SkelMeshToolTest::CompareVertices(First->Evaluate().Vertices, Second->Evaluate().Vertices, 0.0f));
				TestTrue(TEXT("Repeated calls agree in the serialized state"),
					SkelMeshToolTest::AreBuffersEqual(SkelMeshToolTest::SerializeFaceState(*First), SkelMeshToolTest::SerializeFaceState(*Second)));
			});
		});

		Describe("DNA data extraction for conforming", [this]()
		{
			It("Extract the body LOD0 vertices when no head DNA is supplied", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				if (!SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no body archetype DNA reader"));
					return;
				}

				const int32 ExpectedCount = StateOps::GetNumBodyLOD0MeshVertices(*SharedModels, /*bInCombined*/ false);

				TArray<FVector3f> OutVertices;
				const UMetaHumanSkeletalMeshEditTool::EImportErrorCode Code =
					StateOps::GetMeshForBodyConformingFromDna(*SharedModels, SharedModels->BodyArchetypeDna.ToSharedRef(), /*InHeadDna*/ nullptr, OutVertices);

				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Extraction succeeds"), Code, UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success);
				TestEqual(TEXT("One vertex per body LOD0 vertex"), OutVertices.Num(), ExpectedCount);

				// The result is the reader's own LOD0 positions repacked, so this is a direct data comparison,
				// not a recomputation of what the function does.
				TestTrue(TEXT("The extracted vertices are the DNA's LOD0 positions"),
					SkelMeshToolTest::CompareVertices(SkelMeshToolTest::ReadDnaLod0Vertices(SharedModels->BodyArchetypeDna), OutVertices, 0.0f));
			});

			It("Reject body DNA whose vertex count does not match the model", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				if (!SharedModels->FaceArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no face archetype DNA reader"));
					return;
				}

				// The face archetype has a different LOD0 vertex count from the body model, so it stands in
				// for any DNA that does not belong to this body.
				const int32 BodyModelCount = StateOps::GetNumBodyLOD0MeshVertices(*SharedModels, false);
				const int32 FaceDnaCount = SharedModels->FaceArchetypeDna->GetVertexPositionCount(0);
				TestNotEqual(TEXT("The stand-in DNA really has a different vertex count"), FaceDnaCount, BodyModelCount);

				// Pre-filled so the "cleared on failure" half of the contract is observable.
				TArray<FVector3f> OutVertices;
				OutVertices.Add(FVector3f(1.0f, 2.0f, 3.0f));

				const UMetaHumanSkeletalMeshEditTool::EImportErrorCode Code =
					StateOps::GetMeshForBodyConformingFromDna(*SharedModels, SharedModels->FaceArchetypeDna.ToSharedRef(), nullptr, OutVertices);

				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("A mis-sized body DNA is rejected"), Code, UMetaHumanSkeletalMeshEditTool::EImportErrorCode::InvalidInputData);
				TestEqual(TEXT("The out-param is cleared on failure"), OutVertices.Num(), 0);
			});

			It("Scatter the body vertices into the combined mesh when head DNA is supplied", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				if (!SharedModels->BodyArchetypeDna.IsValid() || !SharedModels->FaceArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no face and/or body archetype DNA reader"));
					return;
				}

				// The head DNA's LOD0 count has to match the face archetype's, so the face archetype itself
				// is the only head DNA available here.
				const int32 CombinedCount = StateOps::GetNumBodyLOD0MeshVertices(*SharedModels, /*bInCombined*/ true);
				const TArray<int32> Mapping = StateOps::GetBodyToCombinedMapping(*SharedModels);
				const TArray<FVector3f> BodyDnaVertices = SkelMeshToolTest::ReadDnaLod0Vertices(SharedModels->BodyArchetypeDna);
				const TArray<FVector3f> HeadDnaVertices = SkelMeshToolTest::ReadDnaLod0Vertices(SharedModels->FaceArchetypeDna);

				TArray<FVector3f> OutVertices;
				const UMetaHumanSkeletalMeshEditTool::EImportErrorCode Code = StateOps::GetMeshForBodyConformingFromDna(
					*SharedModels, SharedModels->BodyArchetypeDna.ToSharedRef(), SharedModels->FaceArchetypeDna, OutVertices);

				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Extraction succeeds"), Code, UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success);
				TestEqual(TEXT("The result covers the combined mesh"), OutVertices.Num(), CombinedCount);
				if (OutVertices.Num() != CombinedCount || Mapping.Num() != BodyDnaVertices.Num())
				{
					AddError(FString::Printf(TEXT("Cannot check the scatter: %i vertices out, %i mapping entries, %i body DNA vertices"), OutVertices.Num(), Mapping.Num(), BodyDnaVertices.Num()));
					return;
				}

				// Documented contract: each body vertex lands at its mapped index in the combined array.
				int32 MisplacedCount = 0;
				for (int32 BodyIndex = 0; BodyIndex < Mapping.Num(); ++BodyIndex)
				{
					if (!OutVertices[Mapping[BodyIndex]].Equals(BodyDnaVertices[BodyIndex], 0.0f))
					{
						++MisplacedCount;
					}
				}
				TestEqual(TEXT("Every body vertex is scattered to its mapped combined index"), MisplacedCount, 0);

				// Checked over every unmapped index, not just the first, so a write that got only the first
				// one right would not pass. Also checks that no combined vertex is left uninitialized.
				int32 HeadMismatchCount = 0;
				int32 HeadCheckedCount = 0;

				TSet<int32> MappedIndices(Mapping);
				int32 UninitialisedCount = 0;
				int32 FirstUnmappedIndex = INDEX_NONE;
				for (int32 CombinedIndex = 0; CombinedIndex < CombinedCount; ++CombinedIndex)
				{
					if (MappedIndices.Contains(CombinedIndex))
					{
						continue;
					}
					if (CombinedIndex >= HeadDnaVertices.Num())
					{
						++UninitialisedCount;
						continue;
					}

					if (FirstUnmappedIndex == INDEX_NONE)
					{
						FirstUnmappedIndex = CombinedIndex;
					}

					++HeadCheckedCount;
					if (!OutVertices[CombinedIndex].Equals(HeadDnaVertices[CombinedIndex], 0.0f))
					{
						++HeadMismatchCount;
					}
				}
				AddInfo(FString::Printf(TEXT("Combined mesh %i vertices: %i mapped from the body, head DNA supplies %i, %i left uninitialized."),
					CombinedCount, Mapping.Num(), HeadDnaVertices.Num(), UninitialisedCount));
				TestEqual(TEXT("No combined vertex is left uninitialized"), UninitialisedCount, 0);

				if (FirstUnmappedIndex != INDEX_NONE)
				{
					AddInfo(FString::Printf(TEXT("%i unmapped combined vertices come from the head DNA (first is %i)."), HeadCheckedCount, FirstUnmappedIndex));
					TestEqual(TEXT("Every unmapped combined vertex comes from the head DNA"), HeadMismatchCount, 0);
				}
				else
				{
					AddWarning(TEXT("The mapping covers every combined vertex, so the head DNA's contribution is unobservable in this row."));
				}
			});

			It("Reject head DNA whose vertex count does not match the face archetype", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				if (!SharedModels->BodyArchetypeDna.IsValid() || !SharedModels->FaceArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no face and/or body archetype DNA reader"));
					return;
				}

				// Body DNA as the head argument: valid body, wrong head. The body count is checked first, so
				// this reaches the head check with a good body.
				const int32 FaceArchetypeCount = SharedModels->FaceArchetypeDna->GetVertexPositionCount(0);
				const int32 BodyArchetypeCount = SharedModels->BodyArchetypeDna->GetVertexPositionCount(0);
				TestNotEqual(TEXT("The stand-in head DNA really has a different vertex count"), BodyArchetypeCount, FaceArchetypeCount);

				TArray<FVector3f> OutVertices;
				OutVertices.Add(FVector3f(1.0f, 2.0f, 3.0f));

				const UMetaHumanSkeletalMeshEditTool::EImportErrorCode Code = StateOps::GetMeshForBodyConformingFromDna(
					*SharedModels, SharedModels->BodyArchetypeDna.ToSharedRef(), SharedModels->BodyArchetypeDna, OutVertices);

				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("A mis-sized head DNA is rejected"), Code, UMetaHumanSkeletalMeshEditTool::EImportErrorCode::InvalidHeadMesh);
				TestEqual(TEXT("The out-param is cleared on failure"), OutVertices.Num(), 0);
			});

			It("Extract joint translations and rotations in UE space", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				if (!SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no body archetype DNA reader"));
					return;
				}

				TSharedRef<IDNAReader> BodyDna = SharedModels->BodyArchetypeDna.ToSharedRef();
				const int32 JointCount = BodyDna->GetJointCount();

				TArray<FVector3f> Translations;
				TArray<FVector3f> Rotations;
				const UMetaHumanSkeletalMeshEditTool::EImportErrorCode Code =
					StateOps::GetJointsForBodyConformingFromDna(*SharedModels, BodyDna, Translations, Rotations);

				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Extraction succeeds"), Code, UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success);
				TestEqual(TEXT("One translation per joint"), Translations.Num(), JointCount);
				TestEqual(TEXT("One rotation per joint"), Rotations.Num(), JointCount);
				if (Rotations.Num() != JointCount || JointCount <= 0)
				{
					AddError(TEXT("Cannot check the joint conversion without one rotation per joint"));
					return;
				}

				// Two properties make the axis remap and unit conversion observable without reimplementing the
				// formula: (1) the values are radians, so an unconverted degrees value lands far outside
				// [-2pi, 2pi]; (2) the components are a permutation of the DNA's, but not the identity one.
				float LargestComponent = 0.0f;
				int32 NonZeroRotationCount = 0;
				int32 PermutedJointCount = 0;
				int32 NonPermutationCount = 0;
				int32 WrongMappingCount = 0;
				int32 FirstWrongMappingIndex = INDEX_NONE;
				for (int32 JointIndex = 0; JointIndex < JointCount; ++JointIndex)
				{
					const FVector3f Rotation = Rotations[JointIndex];
					LargestComponent = FMath::Max(LargestComponent, Rotation.GetAbsMax());
					if (!Rotation.IsNearlyZero())
					{
						++NonZeroRotationCount;
					}

					const FVector DnaRotation = BodyDna->GetNeutralJointRotation(JointIndex);
					const FVector3f AsRadians(
						FMath::DegreesToRadians((float)DnaRotation.X),
						FMath::DegreesToRadians((float)DnaRotation.Y),
						FMath::DegreesToRadians((float)DnaRotation.Z));

					TArray<float> Extracted = { Rotation.X, Rotation.Y, Rotation.Z };
					TArray<float> Expected = { AsRadians.X, AsRadians.Y, AsRadians.Z };
					Extracted.Sort();
					Expected.Sort();
					bool bIsPermutation = true;
					for (int32 Component = 0; Component < 3; ++Component)
					{
						bIsPermutation &= FMath::IsNearlyEqual(Extracted[Component], Expected[Component], 1.0e-4f);
					}
					if (!bIsPermutation)
					{
						++NonPermutationCount;
					}
					else if (!Rotation.Equals(AsRadians, 1.0e-4f))
					{
						++PermutedJointCount;
					}

					// Pin which permutation, not just "a permutation": swapping the remap order would satisfy
					// both properties above while silently breaking the UE-space conversion. The mapping is
					// pinned deliberately: UE (X, Y, Z) takes the DNA's (Z, X, Y).
					const FVector3f DocumentedMapping(AsRadians.Z, AsRadians.X, AsRadians.Y);
					if (!Rotation.Equals(DocumentedMapping, 1.0e-4f))
					{
						++WrongMappingCount;
						if (FirstWrongMappingIndex == INDEX_NONE)
						{
							FirstWrongMappingIndex = JointIndex;
						}
					}
				}

				AddInfo(FString::Printf(TEXT("%i joints: %i non-zero rotations, largest component %f rad, %i genuinely permuted, %i not a permutation of the DNA values."),
					JointCount, NonZeroRotationCount, LargestComponent, PermutedJointCount, NonPermutationCount));

				TestTrue(TEXT("At least one joint has a non-zero rotation"), NonZeroRotationCount > 0);
				TestTrue(FString::Printf(TEXT("Rotations are radians, not degrees (largest component %f)"), LargestComponent), LargestComponent <= 2.0f * PI + 0.01f);
				TestEqual(TEXT("Every rotation is a permutation of the DNA's own components"), NonPermutationCount, 0);
				TestTrue(TEXT("The axes are remapped rather than copied through"), PermutedJointCount > 0);

				if (WrongMappingCount > 0 && FirstWrongMappingIndex != INDEX_NONE)
				{
					const FVector DnaRotation = BodyDna->GetNeutralJointRotation(FirstWrongMappingIndex);
					AddError(FString::Printf(TEXT("Joint %i: expected the DNA's (Z, X, Y) degrees (%f, %f, %f) as radians, got (%f, %f, %f)"),
						FirstWrongMappingIndex, DnaRotation.Z, DnaRotation.X, DnaRotation.Y,
						Rotations[FirstWrongMappingIndex].X, Rotations[FirstWrongMappingIndex].Y, Rotations[FirstWrongMappingIndex].Z));
				}
				TestEqual(TEXT("Every rotation uses the documented (Z, X, Y) axis mapping"), WrongMappingCount, 0);

				bool bAnyNonZeroTranslation = false;
				for (const FVector3f& Translation : Translations)
				{
					bAnyNonZeroTranslation |= !Translation.IsNearlyZero();
				}
				TestTrue(TEXT("At least one joint translation is non-zero"), bAnyNonZeroTranslation);
			});

			It("Reject body DNA with the wrong joint count", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				if (!SharedModels->FaceArchetypeDna.IsValid() || !SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no face and/or body archetype DNA reader"));
					return;
				}

				const int32 BodyJointCount = SharedModels->BodyArchetypeDna->GetJointCount();
				const int32 FaceJointCount = SharedModels->FaceArchetypeDna->GetJointCount();
				if (BodyJointCount == FaceJointCount)
				{
					SkelMeshToolTest::SkipRow(*this, TEXT("the face and body archetypes report the same joint count, so no stand-in DNA can trip the joint-count guard here"));
					return;
				}

				TArray<FVector3f> Translations;
				TArray<FVector3f> Rotations;
				Translations.Add(FVector3f(1.0f, 2.0f, 3.0f));
				Rotations.Add(FVector3f(4.0f, 5.0f, 6.0f));

				const UMetaHumanSkeletalMeshEditTool::EImportErrorCode Code =
					StateOps::GetJointsForBodyConformingFromDna(*SharedModels, SharedModels->FaceArchetypeDna.ToSharedRef(), Translations, Rotations);

				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("A joint-count mismatch is rejected"), Code, UMetaHumanSkeletalMeshEditTool::EImportErrorCode::InvalidInputBones);
				TestEqual(TEXT("The translation out-param is cleared on failure"), Translations.Num(), 0);
				TestEqual(TEXT("The rotation out-param is cleared on failure"), Rotations.Num(), 0);
			});

			It("Report a general error when the models carry no archetype reader", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				if (!SharedModels->BodyArchetypeDna.IsValid())
				{
					AddError(TEXT("The shared identity models carry no body archetype DNA reader"));
					return;
				}

				AddExpectedError(TEXT("archetype DNA reader missing from identity models"), EAutomationExpectedErrorFlags::Contains, 2);

				// A copy of the shared models with one reader removed is the only way to exercise this path.
				// The shared models themselves must never be modified.
				UMetaHumanSkeletalMeshEditTool::FIdentityModels ModelsWithoutFaceDna = *SharedModels;
				ModelsWithoutFaceDna.FaceArchetypeDna = nullptr;

				TArray<FVector3f> OutVertices;
				OutVertices.Add(FVector3f(1.0f, 2.0f, 3.0f));
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Mesh extraction fails without the face archetype reader"),
					StateOps::GetMeshForBodyConformingFromDna(ModelsWithoutFaceDna, SharedModels->BodyArchetypeDna.ToSharedRef(), SharedModels->BodyArchetypeDna, OutVertices),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::GeneralError);
				TestEqual(TEXT("The out-param is cleared"), OutVertices.Num(), 0);

				UMetaHumanSkeletalMeshEditTool::FIdentityModels ModelsWithoutBodyDna = *SharedModels;
				ModelsWithoutBodyDna.BodyArchetypeDna = nullptr;

				// Both out-params are pre-filled: asserting that an array nobody wrote to is empty proves nothing.
				TArray<FVector3f> Translations;
				TArray<FVector3f> Rotations;
				Translations.Add(FVector3f(1.0f, 2.0f, 3.0f));
				Rotations.Add(FVector3f(4.0f, 5.0f, 6.0f));
				SkelMeshToolTest::TestImportErrorCode(*this, TEXT("Joint extraction fails without the body archetype reader"),
					StateOps::GetJointsForBodyConformingFromDna(ModelsWithoutBodyDna, SharedModels->BodyArchetypeDna.ToSharedRef(), Translations, Rotations),
					UMetaHumanSkeletalMeshEditTool::EImportErrorCode::GeneralError);
				TestEqual(TEXT("The translation out-param is cleared"), Translations.Num(), 0);
				TestEqual(TEXT("The rotation out-param is cleared"), Rotations.Num(), 0);
			});
		});

		Describe("Face and body measurements", [this]()
		{
			It("Report finite, named measurements deterministically", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}

				const TMap<FString, float> Measurements = StateOps::GetFaceAndBodyMeasurements(*SharedModels, *FaceState, *BodyState);
				TestTrue(TEXT("Measurements are reported"), Measurements.Num() > 0);

				TArray<FString> Names;
				Measurements.GetKeys(Names);
				Names.Sort();
				AddInfo(FString::Printf(TEXT("%i measurements reported: %s"), Names.Num(), *FString::Join(Names, TEXT(", "))));

				int32 NonFiniteCount = 0;
				int32 NamelessCount = 0;
				for (const TPair<FString, float>& Measurement : Measurements)
				{
					if (!FMath::IsFinite(Measurement.Value))
					{
						++NonFiniteCount;
					}
					if (Measurement.Key.IsEmpty())
					{
						++NamelessCount;
					}
				}
				TestEqual(TEXT("Every measurement is finite"), NonFiniteCount, 0);
				TestEqual(TEXT("Every measurement is named"), NamelessCount, 0);

				// Separately created states, not two calls on the same one: the model caches its evaluation, so
				// a repeat call cannot distinguish determinism from a cache hit.
				TSharedPtr<FFaceState> SecondFace = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> SecondBody = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!SecondFace.IsValid() || !SecondBody.IsValid())
				{
					return;
				}

				const TMap<FString, float> Repeat = StateOps::GetFaceAndBodyMeasurements(*SharedModels, *SecondFace, *SecondBody);
				TestEqual(TEXT("The same inputs report the same number of measurements"), Repeat.Num(), Measurements.Num());
				int32 DifferingValueCount = 0;
				for (const TPair<FString, float>& Measurement : Measurements)
				{
					const float* RepeatValue = Repeat.Find(Measurement.Key);
					if (RepeatValue == nullptr || !FMath::IsNearlyEqual(*RepeatValue, Measurement.Value))
					{
						++DifferingValueCount;
					}
				}
				TestEqual(TEXT("The same inputs report the same values"), DifferingValueCount, 0);
			});

			It("Measure the body it is given", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> ArchetypeBody = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !ArchetypeBody.IsValid())
				{
					return;
				}

				TSharedPtr<FBodyState> ReshapedBody = SkelMeshToolTest::RequireDistinctPreset(*this, *ArchetypeBody);
				if (!ReshapedBody.IsValid())
				{
					return;
				}

				const TMap<FString, float> FromArchetype = StateOps::GetFaceAndBodyMeasurements(*SharedModels, *FaceState, *ArchetypeBody);
				const TMap<FString, float> FromReshaped = StateOps::GetFaceAndBodyMeasurements(*SharedModels, *FaceState, *ReshapedBody);

				// Keys that disappear are counted rather than skipped: comparing only keys present in both maps
				// would read a reshape that dropped half the measurements as "no change" for those entries.
				int32 ChangedCount = 0;
				int32 MissingCount = 0;
				for (const TPair<FString, float>& Measurement : FromArchetype)
				{
					const float* ReshapedValue = FromReshaped.Find(Measurement.Key);
					if (ReshapedValue == nullptr)
					{
						++MissingCount;
					}
					else if (!FMath::IsNearlyEqual(*ReshapedValue, Measurement.Value))
					{
						++ChangedCount;
					}
				}
				AddInfo(FString::Printf(TEXT("Reshaping the body changed %i of %i measurements, %i disappeared."), ChangedCount, FromArchetype.Num(), MissingCount));
				TestEqual(TEXT("Reshaping the body does not drop measurements"), MissingCount, 0);
				TestEqual(TEXT("Reshaping the body does not add measurements"), FromReshaped.Num(), FromArchetype.Num());
				TestTrue(TEXT("Reshaping the body changes at least one measurement"), ChangedCount > 0);
			});

			It("Include a face contribution alongside the body", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}

				AddExpectedError(TEXT("Face archetype DNA reader missing from identity models"), EAutomationExpectedErrorFlags::Contains, 1);

				// The face reaches the measurement through the head vertices harvested from the archetype
				// reader, so removing it isolates the face contribution.
				UMetaHumanSkeletalMeshEditTool::FIdentityModels ModelsWithoutFaceDna = *SharedModels;
				ModelsWithoutFaceDna.FaceArchetypeDna = nullptr;

				const TMap<FString, float> WithFace = StateOps::GetFaceAndBodyMeasurements(*SharedModels, *FaceState, *BodyState);
				const TMap<FString, float> BodyOnly = StateOps::GetFaceAndBodyMeasurements(ModelsWithoutFaceDna, *FaceState, *BodyState);

				// Body-only is a documented degraded result, not a failure: it still measures.
				TestTrue(TEXT("Body-only measurement still reports values"), BodyOnly.Num() > 0);

				int32 ChangedCount = 0;
				int32 MissingCount = 0;
				for (const TPair<FString, float>& Measurement : WithFace)
				{
					const float* BodyOnlyValue = BodyOnly.Find(Measurement.Key);
					if (BodyOnlyValue == nullptr)
					{
						++MissingCount;
					}
					else if (!FMath::IsNearlyEqual(*BodyOnlyValue, Measurement.Value))
					{
						++ChangedCount;
					}
				}
				AddInfo(FString::Printf(TEXT("Dropping the face archetype reader: %i of %i measurements changed value, %i disappeared."),
					ChangedCount, WithFace.Num(), MissingCount));
				TestTrue(TEXT("The face contributes to the measurements"), ChangedCount > 0 || MissingCount > 0);
			});
		});

		Describe("State evaluate", [this]()
		{
			It("Produce no non-finite values in any query", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}
				FaceState->AddLandmark(0);

				// A NaN reaching a mesh or a UI widget is silent until something downstream renders wrongly.
				// This checks every query and every write in one place.
				auto CheckVertices = [this](const FString& InLabel, TConstArrayView<FVector3f> InVertices)
				{
					int32 NonFiniteCount = 0;
					for (const FVector3f& Vertex : InVertices)
					{
						if (Vertex.ContainsNaN() || !FMath::IsFinite(Vertex.X) || !FMath::IsFinite(Vertex.Y) || !FMath::IsFinite(Vertex.Z))
						{
							++NonFiniteCount;
						}
					}
					TestTrue(FString::Printf(TEXT("%s has data"), *InLabel), InVertices.Num() > 0);
					TestEqual(FString::Printf(TEXT("%s contains no non-finite values (%i entries)"), *InLabel, InVertices.Num()), NonFiniteCount, 0);
				};

				CheckVertices(TEXT("Evaluated face vertices"), FaceState->Evaluate().Vertices);
				CheckVertices(TEXT("Face gizmos"), StateOps::EvaluateFaceGizmos(*FaceState));
				CheckVertices(TEXT("Face landmarks"), StateOps::EvaluateFaceLandmarks(*FaceState));
				CheckVertices(TEXT("Body vertices"), BodyState->GetVerticesAndVertexNormals().Vertices);
				CheckVertices(TEXT("Body vertex normals"), BodyState->GetVerticesAndVertexNormals().VertexNormals);
				CheckVertices(TEXT("Body gizmos"), StateOps::GetBodyGizmos(*BodyState));

				TArray<float> Coefficients;
				StateOps::GetFaceModelCoefficients(*FaceState, Coefficients);
				int32 NonFiniteCoefficients = 0;
				for (float Coefficient : Coefficients)
				{
					if (!FMath::IsFinite(Coefficient))
					{
						++NonFiniteCoefficients;
					}
				}
				TestTrue(TEXT("Face model coefficients have data"), Coefficients.Num() > 0);
				TestEqual(TEXT("Face model coefficients are all finite"), NonFiniteCoefficients, 0);

				int32 NonFiniteConstraints = 0;
				const TArray<FMetaHumanCharacterBodyConstraint> Constraints = StateOps::GetBodyConstraints(*BodyState, false);
				for (const FMetaHumanCharacterBodyConstraint& Constraint : Constraints)
				{
					if (!FMath::IsFinite(Constraint.MinMeasurement) || !FMath::IsFinite(Constraint.MaxMeasurement) || !FMath::IsFinite(Constraint.TargetMeasurement))
					{
						++NonFiniteConstraints;
					}
				}
				TestTrue(TEXT("Body constraints have data"), Constraints.Num() > 0);
				TestEqual(TEXT("Body constraint measurements are all finite"), NonFiniteConstraints, 0);

				TestTrue(TEXT("The body global delta scale is finite"), FMath::IsFinite(StateOps::GetBodyGlobalDeltaScale(*BodyState)));

				// The queries above only read a value back. A NaN would originate in a core, so the writes
				// are checked too.
				CheckVertices(TEXT("Face vertices after a gizmo scale edit"),
					StateOps::SetGizmoScaleCore(*FaceState, 0, 1.4f, /*bInSymmetric*/ true, /*bInEnforceBounds*/ false)->Evaluate().Vertices);
				CheckVertices(TEXT("Face vertices after a landmark translation"),
					StateOps::TranslateLandmarkCore(*FaceState, 0, FVector3f(0.5f, 0.0f, 0.0f), /*bInSymmetric*/ false)->Evaluate().Vertices);

				TSharedPtr<FBodyState> ReshapedBody = SkelMeshToolTest::MakeReshapedBodyState(*BodyState);
				if (ReshapedBody.IsValid())
				{
					CheckVertices(TEXT("Body vertices after a constraint reshape"), ReshapedBody->GetVerticesAndVertexNormals().Vertices);
					CheckVertices(TEXT("Body vertex normals after a constraint reshape"), ReshapedBody->GetVerticesAndVertexNormals().VertexNormals);
					CheckVertices(TEXT("Body gizmos after a constraint reshape"), StateOps::GetBodyGizmos(*ReshapedBody));
				}
				else
				{
					AddInfo(TEXT("The body model exposes no constraints, so the body writes are not checked."));
				}
			});

			It("Produce states that survive a serialize round-trip after being modified", [this]()
			{
				if (!SharedModels)
				{
					return;
				}

				TSharedPtr<FFaceState> FaceState = SkelMeshToolTest::RequireArchetypeFaceState(*this);
				TSharedPtr<FBodyState> BodyState = SkelMeshToolTest::RequireArchetypeBodyState(*this);
				if (!FaceState.IsValid() || !BodyState.IsValid())
				{
					return;
				}

				// A core's output carries edits the archetype does not, so a field that fails to serialize
				// would only show up once something wrote it.
				TSharedRef<FFaceState> EditedFace = StateOps::SetGizmoScaleCore(*FaceState, 0, 1.4f, /*bSymmetric*/ true, false);
				const FSharedBuffer EditedFaceBytes = SkelMeshToolTest::SerializeFaceState(EditedFace.Get());
				TestTrue(TEXT("The edited face state serializes"), EditedFaceBytes.GetSize() > 0);
				TestTrue(TEXT("The edit reached the serialized state"),
					SkelMeshToolTest::BuffersDiffer(SkelMeshToolTest::SerializeFaceState(*FaceState), EditedFaceBytes));

				TSharedPtr<FFaceState> RestoredFace = SkelMeshToolTest::MakeArchetypeFaceState();
				if (!RestoredFace.IsValid() || !RestoredFace->Deserialize(EditedFaceBytes))
				{
					AddError(TEXT("Failed to deserialize the edited face state"));
					return;
				}
				TestTrue(TEXT("An edited face state round-trips byte-for-byte"),
					SkelMeshToolTest::AreBuffersEqual(EditedFaceBytes, SkelMeshToolTest::SerializeFaceState(*RestoredFace)));

				// Identical bytes should mean identical evaluation, but the face state carries fields that do
				// not serialize at all, so this is checked directly rather than assumed.
				TestTrue(TEXT("The restored face state evaluates to the same geometry"),
					SkelMeshToolTest::CompareVertices(EditedFace->Evaluate().Vertices, RestoredFace->Evaluate().Vertices, 0.0f));

				// The same for the body, whose blend result is the state the session sets after a region edit.
				TSharedPtr<const FBodyState> Preset = SkelMeshToolTest::RequireDistinctPreset(*this, *BodyState);
				if (!Preset.IsValid())
				{
					return;
				}
				const TArray<TSharedPtr<const FBodyState>> Presets = { Preset };
				const TArray<float> Weights = { 1.0f };

				TSharedPtr<FBodyState> BlendedBody = StateOps::BlendBodyRegionCore(*BodyState, 0, EBodyBlendOptions::Both, Presets, Weights);
				if (!BlendedBody.IsValid())
				{
					AddError(TEXT("BlendBodyRegionCore returned no state"));
					return;
				}

				const FSharedBuffer BlendedBodyBytes = SkelMeshToolTest::SerializeBodyState(*BlendedBody);
				TestTrue(TEXT("The blended body state serializes"), BlendedBodyBytes.GetSize() > 0);

				TSharedPtr<FBodyState> RestoredBody = SkelMeshToolTest::MakeArchetypeBodyState();
				if (!RestoredBody.IsValid() || !RestoredBody->Deserialize(BlendedBodyBytes))
				{
					AddError(TEXT("Failed to deserialize the blended body state"));
					return;
				}
				TestTrue(TEXT("A blended body state round-trips byte-for-byte"),
					SkelMeshToolTest::AreBuffersEqual(BlendedBodyBytes, SkelMeshToolTest::SerializeBodyState(*RestoredBody)));

				TestTrue(TEXT("The restored body state evaluates to the same geometry"),
					SkelMeshToolTest::CompareVertices(BlendedBody->GetVerticesAndVertexNormals().Vertices, RestoredBody->GetVerticesAndVertexNormals().Vertices, 0.0f));
			});
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
