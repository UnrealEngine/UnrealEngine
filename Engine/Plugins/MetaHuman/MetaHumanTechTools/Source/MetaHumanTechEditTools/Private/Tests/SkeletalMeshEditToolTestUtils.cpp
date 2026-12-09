// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshEditToolTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MetaHumanCommonDataUtils.h"
#include "MetaHumanMeshMerge.h"
#include "MetaHumanResourceArchiveData.h"
#include "MetaHumanRigEvaluatedState.h"
#include "MetaHumanSkeletalMeshEditToolConfig.h"
#include "MetaHumanTechEditToolsLog.h"

#include "Animation/Skeleton.h"
#include "DNA.h"
#include "DNAReader.h"
#include "DNAUtils.h"
#include "SkelMeshDNAUtils.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "MeshDescription.h"
#include "SkeletalMeshAttributes.h"
#include "UObject/Package.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Crc.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace UE::MetaHuman::SkelMeshToolTest
{
	namespace Private
	{
		static const TCHAR* FaceModelSubPath = TEXT("/MetaHumanCharacter/Face/IdentityTemplate");
		static const TCHAR* BodyModelSubPath = TEXT("/MetaHumanCharacter/Body/IdentityTemplate");
		static const TCHAR* LegacyBodiesSubPath = TEXT("/MetaHumanCharacter/Optional/Body/FixedCompatibility");

		static bool AllPathsExist(const UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams& InParams)
		{
			IFileManager& FileManager = IFileManager::Get();

			const bool bDirectoriesExist =
				FileManager.DirectoryExists(*FPaths::ConvertRelativePathToFull(InParams.FaceModelPath)) &&
				FileManager.DirectoryExists(*FPaths::ConvertRelativePathToFull(InParams.BodyModelPath)) &&
				FileManager.DirectoryExists(*FPaths::ConvertRelativePathToFull(InParams.LegacyBodiesPath));

			const bool bFilesExist =
				FileManager.FileExists(*InParams.CombinedBodyDnaPath) &&
				FileManager.FileExists(*InParams.FaceArchetypeDnaPath) &&
				FileManager.FileExists(*InParams.BodyArchetypeDnaPath);

			return bDirectoriesExist && bFilesExist;
		}
	}

	// Temporary work around for loading model data for testing MHC SKM editing
	// TODO: add testing for other models
	FString GetMetaHumanCharacterContentDir()
	{
		if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("MetaHumanCharacter")))
		{
			// The model resource loader requires a relative base path with the plugin content anchor.
			FString ContentDir = Plugin->GetContentDir();
			if (!FPaths::IsRelative(ContentDir) && !FPaths::MakePathRelativeTo(ContentDir, FPlatformProcess::BaseDir()))
			{
				return FString();
			}
			return ContentDir;
		}
		return FString();
	}

	bool ResolveIdentityModelInitParams(UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams& OutParams)
	{
		UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams Params;
		Params.FaceModelPath = FPackageName::LongPackageNameToFilename(Private::FaceModelSubPath);
		Params.BodyModelPath = FPackageName::LongPackageNameToFilename(Private::BodyModelSubPath);
		Params.LegacyBodiesPath = FPackageName::LongPackageNameToFilename(Private::LegacyBodiesSubPath);
		Params.CombinedBodyDnaPath = FMetaHumanCommonDataUtils::GetBodyDNAFilesystemPath();
		Params.FaceArchetypeDnaPath = FMetaHumanCommonDataUtils::GetArchetypeDNAPath(EMetaHumanImportDNAType::Face);
		Params.BodyArchetypeDnaPath = FMetaHumanCommonDataUtils::GetArchetypeDNAPath(EMetaHumanImportDNAType::Body);
		Params.HeadOrientation = EMetaHumanCharacterOrientation::Y_UP;

		// Declares the layout of the MetaHuman content these fixtures load.
		Params.HeadFitPartMeshIndices = GetHeadPartDnaMeshIndices();

		if (!Private::AllPathsExist(Params))
		{
			return false;
		}

		OutParams = MoveTemp(Params);
		return true;
	}

	const UMetaHumanSkeletalMeshEditTool::FIdentityModels* GetSharedIdentityModels()
	{
		// Built at most once per process: identity-model initialization is expensive, and the models are
		// immutable as far as the tests are concerned.
		static bool bBuildAttempted = false;
		static TSharedPtr<UMetaHumanSkeletalMeshEditTool::FIdentityModels> SharedModels;

		if (!bBuildAttempted)
		{
			bBuildAttempted = true;

			UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams Params;
			if (ResolveIdentityModelInitParams(Params))
			{
				UMetaHumanSkeletalMeshEditTool::FIdentityModels Models = UMetaHumanSkeletalMeshEditTool::CreateIdentityModels(Params);

				// Require archetype readers so DNA, fit, and measurement tests cannot pass without their inputs.
				
				
				const bool bModelsUsable =
					Models.Face.IsValid() &&
					Models.Body.IsValid() &&
					Models.FaceArchetypeDna.IsValid() &&
					Models.BodyArchetypeDna.IsValid() &&
					Models.CombinedArchetypeDna.IsValid();

				if (bModelsUsable)
				{
					SharedModels = MakeShared<UMetaHumanSkeletalMeshEditTool::FIdentityModels>(MoveTemp(Models));
				}
			}
		}

		return SharedModels.Get();
	}

	TSharedPtr<FMetaHumanCharacterIdentity::FState> MakeArchetypeFaceState()
	{
		if (const UMetaHumanSkeletalMeshEditTool::FIdentityModels* Models = GetSharedIdentityModels())
		{
			return Models->Face->CreateState();
		}
		return nullptr;
	}

	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> MakeArchetypeBodyState()
	{
		if (const UMetaHumanSkeletalMeshEditTool::FIdentityModels* Models = GetSharedIdentityModels())
		{
			return Models->Body->CreateState();
		}
		return nullptr;
	}

	TSharedPtr<FMetaHumanCharacterIdentity::FState> RequireArchetypeFaceState(FAutomationTestBase& InTest)
	{
		TSharedPtr<FMetaHumanCharacterIdentity::FState> State = MakeArchetypeFaceState();
		if (!State.IsValid())
		{
			InTest.AddError(TEXT("Failed to create the archetype face state"));
		}
		return State;
	}

	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> RequireArchetypeBodyState(FAutomationTestBase& InTest)
	{
		TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> State = MakeArchetypeBodyState();
		if (!State.IsValid())
		{
			InTest.AddError(TEXT("Failed to create the archetype body state"));
		}
		return State;
	}

	void SkipRow(FAutomationTestBase& InTest, const FString& InReason)
	{
		InTest.AddInfo(FString::Printf(TEXT("SKIPPED: %s."), *InReason));
	}

	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> MakeReshapedBodyState(const FMetaHumanCharacterBodyIdentity::FState& InBaseState)
	{
		TSharedRef<FMetaHumanCharacterBodyIdentity::FState> Reshaped = MakeShared<FMetaHumanCharacterBodyIdentity::FState>(InBaseState);

		TArray<FMetaHumanCharacterBodyConstraint> Constraints = Reshaped->GetBodyConstraints(/*bScaleMeasurementRangesWithHeight*/ false);
		if (Constraints.IsEmpty())
		{
			return nullptr;
		}

		// Driving the first constraint to the top of its permitted range is the largest change available
		// through the measurement API. This keeps the difference well clear of solver noise.
		Constraints[0].bIsActive = true;
		Constraints[0].TargetMeasurement = Constraints[0].MaxMeasurement;
		Reshaped->EvaluateBodyConstraints(Constraints);

		return Reshaped;
	}

	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> RequireDistinctPreset(FAutomationTestBase& InTest, const FMetaHumanCharacterBodyIdentity::FState& InBaseState)
	{
		TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> Preset = MakeReshapedBodyState(InBaseState);
		if (!Preset.IsValid())
		{
			SkipRow(InTest, TEXT("the body model exposes no constraints, so a distinct preset cannot be built"));
			return nullptr;
		}

		// Require a preset that differs from the base so tests can detect an edit that does nothing.
		
		float PresetDelta = 0.0f;
		const bool bPresetDiffers = VerticesDiffer(InBaseState.GetVerticesAndVertexNormals().Vertices, Preset->GetVerticesAndVertexNormals().Vertices, 0.0f, PresetDelta);
		InTest.TestTrue(FString::Printf(TEXT("The preset differs from the base state (max %f cm)"), PresetDelta), bPresetDiffers);
		if (!bPresetDiffers)
		{
			return nullptr;
		}

		return Preset;
	}

	bool MakeArchetypeEditState(UMetaHumanSkeletalMeshEditTool::FEditState& OutState)
	{
		TSharedPtr<FMetaHumanCharacterIdentity::FState> FaceState = MakeArchetypeFaceState();
		TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> BodyState = MakeArchetypeBodyState();
		if (!FaceState.IsValid() || !BodyState.IsValid())
		{
			return false;
		}

		// Built into a local and published only on success, so a caller that ignores the return value
		// cannot pick up a half-filled state. This is the same contract the tier under test must honor.
		UMetaHumanSkeletalMeshEditTool::FEditState State;
		State.FaceStateData = SerializeFaceState(*FaceState);
		State.BodyStateData = SerializeBodyState(*BodyState);
		if (State.FaceStateData.GetSize() == 0 || State.BodyStateData.GetSize() == 0)
		{
			return false;
		}

		// Match archetype settings, texture index, and head scale so restoration preserves its shape.
		
		const FMetaHumanCharacterIdentity::FSettings Settings = FaceState->GetSettings();
		State.FaceEvaluationSettings.GlobalDelta = Settings.GlobalVertexDeltaScale();
		State.FaceEvaluationSettings.HighFrequencyDelta = Settings.GlobalHighFrequencyScale();
		State.FaceEvaluationSettings.HeadScale = FaceState->GetFaceScale();
		State.FaceTextureIndex = FaceState->GetHighFrequencyVariant();

		OutState = MoveTemp(State);
		return true;
	}

	FSharedBuffer SerializeFaceState(const FMetaHumanCharacterIdentity::FState& InState)
	{
		FSharedBuffer Buffer;
		InState.Serialize(Buffer);
		return Buffer;
	}

	FSharedBuffer SerializeBodyState(const FMetaHumanCharacterBodyIdentity::FState& InState)
	{
		FSharedBuffer Buffer;
		if (!InState.Serialize(Buffer))
		{
			return FSharedBuffer();
		}
		return Buffer;
	}

	bool AreBuffersEqual(const FSharedBuffer& InLhs, const FSharedBuffer& InRhs)
	{
		// Reject empty serialization buffers; Serialize returns no status, and two failed results must not count as
		// unchanged.
		
		
		if (InLhs.GetSize() == 0 || InRhs.GetSize() == 0)
		{
			return false;
		}
		if (InLhs.GetSize() != InRhs.GetSize())
		{
			return false;
		}
		return FMemory::Memcmp(InLhs.GetData(), InRhs.GetData(), InLhs.GetSize()) == 0;
	}

	bool BuffersDiffer(const FSharedBuffer& InLhs, const FSharedBuffer& InRhs)
	{
		if (InLhs.GetSize() == 0 || InRhs.GetSize() == 0)
		{
			// A buffer that could not be produced is not evidence that the state changed.
			return false;
		}
		return !AreBuffersEqual(InLhs, InRhs);
	}

	FString DescribeBuffer(const FSharedBuffer& InBuffer)
	{
		const uint32 Checksum = InBuffer.GetSize() > 0
			? FCrc::MemCrc32(InBuffer.GetData(), static_cast<int32>(InBuffer.GetSize()))
			: 0;
		return FString::Printf(TEXT("%d bytes, crc 0x%08x"), static_cast<int32>(InBuffer.GetSize()), Checksum);
	}

	// Returns the enumerator name for an import error code. EImportErrorCode is a plain enum, so
	// reflection is unavailable. Only TestImportErrorCode needs this.
	static FString DescribeImportErrorCode(UMetaHumanSkeletalMeshEditTool::EImportErrorCode InCode)
	{
		switch (InCode)
		{
		case UMetaHumanSkeletalMeshEditTool::EImportErrorCode::FittingError:
			return TEXT("FittingError");
		case UMetaHumanSkeletalMeshEditTool::EImportErrorCode::InvalidInputData:
			return TEXT("InvalidInputData");
		case UMetaHumanSkeletalMeshEditTool::EImportErrorCode::InvalidInputBones:
			return TEXT("InvalidInputBones");
		case UMetaHumanSkeletalMeshEditTool::EImportErrorCode::InvalidHeadMesh:
			return TEXT("InvalidHeadMesh");
		case UMetaHumanSkeletalMeshEditTool::EImportErrorCode::InvalidPartMesh:
			return TEXT("InvalidPartMesh");
		case UMetaHumanSkeletalMeshEditTool::EImportErrorCode::NoHeadMeshPresent:
			return TEXT("NoHeadMeshPresent");
		case UMetaHumanSkeletalMeshEditTool::EImportErrorCode::IdentityNotConformed:
			return TEXT("IdentityNotConformed");
		case UMetaHumanSkeletalMeshEditTool::EImportErrorCode::GeneralError:
			return TEXT("GeneralError");
		case UMetaHumanSkeletalMeshEditTool::EImportErrorCode::CombinedBodyCannotBeImportedAsWholeRig:
			return TEXT("CombinedBodyCannotBeImportedAsWholeRig");
		case UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success:
			return TEXT("Success");
		default:
			break;
		}

		// A new enumerator should show up in the failure message instead of falling through silently.
		return FString::Printf(TEXT("Unknown(%d)"), (int32)InCode);
	}

	void TestImportErrorCode(FAutomationTestBase& InTest, const FString& InWhat, UMetaHumanSkeletalMeshEditTool::EImportErrorCode InActual, UMetaHumanSkeletalMeshEditTool::EImportErrorCode InExpected)
	{
		InTest.TestTrue(FString::Printf(TEXT("%s (expected %s, got %s)"), *InWhat, *DescribeImportErrorCode(InExpected), *DescribeImportErrorCode(InActual)),
			InActual == InExpected);
	}

	bool CompareVertices(TConstArrayView<FVector3f> InLhs, TConstArrayView<FVector3f> InRhs, float InTolerance, float& OutMaxDelta)
	{
		if (InLhs.Num() != InRhs.Num())
		{
			// Report a large delta so mismatched counts cannot pass a caller's tolerance check.
			
			OutMaxDelta = TNumericLimits<float>::Max();
			return false;
		}

		if (InLhs.IsEmpty())
		{
			// Two empty arrays are a double read failure, not sameness (same reasoning as AreBuffersEqual
			// and RefPosesMatch): an observation channel that returned nothing must never satisfy an
			// "unchanged" assertion.
			OutMaxDelta = TNumericLimits<float>::Max();
			return false;
		}

		OutMaxDelta = 0.0f;
		for (int32 VertexIndex = 0; VertexIndex < InLhs.Num(); ++VertexIndex)
		{
			const FVector3f Delta = InLhs[VertexIndex] - InRhs[VertexIndex];
			OutMaxDelta = FMath::Max(OutMaxDelta, Delta.GetAbsMax());
		}

		return OutMaxDelta <= InTolerance;
	}

	bool CompareVertices(TConstArrayView<FVector3f> InLhs, TConstArrayView<FVector3f> InRhs, float InTolerance)
	{
		float UnusedMaxDelta = 0.0f;
		return CompareVertices(InLhs, InRhs, InTolerance, UnusedMaxDelta);
	}

	bool VerticesDiffer(TConstArrayView<FVector3f> InLhs, TConstArrayView<FVector3f> InRhs, float InTolerance, float& OutMaxDelta)
	{
		if (InLhs.Num() != InRhs.Num())
		{
			// A length mismatch is not evidence that an edit landed, so it must not satisfy a "this changed"
			// assertion. Both this and CompareVertices report false, so either phrasing fails on it.
			OutMaxDelta = TNumericLimits<float>::Max();
			return false;
		}

		OutMaxDelta = 0.0f;
		for (int32 VertexIndex = 0; VertexIndex < InLhs.Num(); ++VertexIndex)
		{
			const FVector3f Delta = InLhs[VertexIndex] - InRhs[VertexIndex];
			OutMaxDelta = FMath::Max(OutMaxDelta, Delta.GetAbsMax());
		}

		return OutMaxDelta > InTolerance;
	}

	bool VerticesDiffer(TConstArrayView<FVector3f> InLhs, TConstArrayView<FVector3f> InRhs, float InTolerance)
	{
		float UnusedMaxDelta = 0.0f;
		return VerticesDiffer(InLhs, InRhs, InTolerance, UnusedMaxDelta);
	}

	TArray<FVector3f> ReadDnaLod0Vertices(const TSharedPtr<IDNAReader>& InReader)
	{
		TArray<FVector3f> Vertices;
		if (!InReader.IsValid())
		{
			return Vertices;
		}

		constexpr int32 Lod0 = 0;
		TArrayView<const float> PositionXs = InReader->GetVertexPositionXs(Lod0);
		TArrayView<const float> PositionYs = InReader->GetVertexPositionYs(Lod0);
		TArrayView<const float> PositionZs = InReader->GetVertexPositionZs(Lod0);

		const int32 VertexCount = FMath::Min3(PositionXs.Num(), PositionYs.Num(), PositionZs.Num());
		Vertices.Reserve(VertexCount);
		for (int32 VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
		{
			Vertices.Add(FVector3f(PositionXs[VertexIndex], PositionYs[VertexIndex], PositionZs[VertexIndex]));
		}

		return Vertices;
	}

	TConstArrayView<FVector> GetCardinalAxes()
	{
		static const FVector Axes[] =
		{
			FVector(1.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0),
			FVector(0.0, 1.0, 0.0), FVector(0.0, -1.0, 0.0),
			FVector(0.0, 0.0, 1.0), FVector(0.0, 0.0, -1.0)
		};
		return Axes;
	}

	TArray<FVector3f> HarvestFacePartVertices(const FMetaHumanCharacterIdentity::FState& InState, const TArray<FVector3f>& InEvaluated, int32 InDnaMeshIndex, int32 InCount)
	{
		TArray<FVector3f> PartVertices;
		PartVertices.Reserve(InCount);
		for (int32 VertexIndex = 0; VertexIndex < InCount; ++VertexIndex)
		{
			PartVertices.Add(InState.GetVertex(InEvaluated, InDnaMeshIndex, VertexIndex));
		}
		return PartVertices;
	}

	TArray<FVector3f> HarvestBodyPartVertices(const FMetaHumanCharacterBodyIdentity::FState& InState, const TArray<FVector3f>& InEvaluated, int32 InDnaMeshIndex, int32 InCount)
	{
		TArray<FVector3f> PartVertices;
		PartVertices.Reserve(InCount);
		for (int32 VertexIndex = 0; VertexIndex < InCount; ++VertexIndex)
		{
			PartVertices.Add(InState.GetVertex(InEvaluated, InDnaMeshIndex, VertexIndex));
		}
		return PartVertices;
	}

	const TMap<FName, int32>& GetHeadPartDnaMeshIndices()
	{
		static const TMap<FName, int32> PartMeshIndices =
		{
			{ FName(TEXT("Head")), 0 },
			{ FName(TEXT("Teeth")), 1 },
			{ FName(TEXT("LeftEye")), 3 },
			{ FName(TEXT("RightEye")), 4 }
		};
		return PartMeshIndices;
	}

	bool ResolveCreationParams(UMetaHumanSkeletalMeshEditTool::FCreationParams& OutParams)
	{
		const UMetaHumanSkeletalMeshEditTool::FIdentityModels* Models = GetSharedIdentityModels();
		if (!Models)
		{
			return false;
		}

		// Meshes are built from the archetype DNA, not loaded prebuilt, against the skeletons the MetaHumanCoreTech data utils resolve.
		UMetaHumanSkeletalMeshEditTool::FCreationParams Params;
		Params.OuterForGeneratedAssets = GetTransientPackage();
		Params.bCreateMeshFromDNA = true;
		Params.bBuildArchetypeMeshesFromDna = true;
		Params.FaceSkeleton = TSoftObjectPtr<USkeleton>(FSoftObjectPath(FString(FMetaHumanCommonDataUtils::GetCharacterPluginFaceSkeletonPath()))).LoadSynchronous();
		Params.BodySkeleton = TSoftObjectPtr<USkeleton>(FSoftObjectPath(FString(FMetaHumanCommonDataUtils::GetCharacterPluginBodySkeletonPath()))).LoadSynchronous();
		Params.IdentityModels = MakeShared<UMetaHumanSkeletalMeshEditTool::FIdentityModels>(*Models);

		// The interchange import asserts deep inside its pipeline when the skeleton is absent, so the
		// gate must prove that both skeletons load before any row is allowed to build a mesh.
		if (!Params.FaceSkeleton || !Params.BodySkeleton)
		{
			return false;
		}

		OutParams = MoveTemp(Params);
		return true;
	}

	const FPristineMeshes* GetSharedPristineMeshes()
	{
		// Built at most once per process: each mesh goes through the DNA interchange import, which
		// takes seconds.
		static bool bBuildAttempted = false;
		static FPristineMeshes Pristine;

		if (!bBuildAttempted)
		{
			bBuildAttempted = true;

			const UMetaHumanSkeletalMeshEditTool::FIdentityModels* Models = GetSharedIdentityModels();
			UMetaHumanSkeletalMeshEditTool::FCreationParams Params;
			if (Models && ResolveCreationParams(Params))
			{
				USkeletalMesh* FaceMesh = UMetaHumanSkeletalMeshEditTool::CreateFaceMeshFromDna(Params.FaceSkeleton, GetTransientPackage(), Models->FaceArchetypeDna);
				USkeletalMesh* BodyMesh = UMetaHumanSkeletalMeshEditTool::CreateBodyMeshFromDna(Params.BodySkeleton, GetTransientPackage(), Models->BodyArchetypeDna);

				// Validate every property the E-suite relies on before publishing. A mesh without DNA user
				// data or a buildable neutral-mesh map would make half the suite skip while this gate still
				// reported the fixture as available.
				auto IsMeshUsable = [](USkeletalMesh* InMesh) -> bool
				{
					if (!InMesh)
					{
						return false;
					}
					const FSkeletalMeshModel* Model = InMesh->GetImportedModel();
					if (!Model || Model->LODModels.IsEmpty())
					{
						return false;
					}
					if (!USkelMeshDNAUtils::GetDNAReader(InMesh).IsValid())
					{
						return false;
					}
					const TSharedPtr<FDNAToSkelMeshMap> ProbeMap = MakeShareable(USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(InMesh));
					return ProbeMap.IsValid();
				};

				if (IsMeshUsable(FaceMesh) && IsMeshUsable(BodyMesh))
				{
					Pristine.FaceMesh.Reset(FaceMesh);
					Pristine.BodyMesh.Reset(BodyMesh);
				}
			}
		}

		return (Pristine.FaceMesh.IsValid() && Pristine.BodyMesh.IsValid()) ? &Pristine : nullptr;
	}

	FWorkingMeshFixture MakeWorkingMeshes(bool bInFace, bool bInBody)
	{
		FWorkingMeshFixture Fixture;

		const FPristineMeshes* Pristine = GetSharedPristineMeshes();
		if (!Pristine)
		{
			return Fixture;
		}

		// Give each duplicate private DNA using the Copy policy to isolate test inputs.
		// Do not publish the target if the private reader cannot load.
		UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams DnaPaths;
		const bool bResolvedDnaPaths = ResolveIdentityModelInitParams(DnaPaths);

		auto IsolateMeshDna = [bResolvedDnaPaths](USkeletalMesh* InMesh, const FString& InArchetypeDnaPath) -> bool
		{
			if (!bResolvedDnaPaths || InArchetypeDnaPath.IsEmpty())
			{
				return false;
			}

			TSharedPtr<IDNAReader> PrivateReader = ReadDNAFromFile(InArchetypeDnaPath, EDNADataLayer::All);
			if (!PrivateReader.IsValid())
			{
				return false;
			}

			USkelMeshDNAUtils::SetDNAReader(InMesh, PrivateReader, EDNACopyPolicy::Copy);
			return true;
		};

		// Isolate DNA before building the map; publish the target only after both mesh and map are available.
		
		if (bInFace)
		{
			if (USkeletalMesh* FaceMesh = DuplicateObject(Pristine->FaceMesh.Get(), GetTransientPackage()))
			{
				if (IsolateMeshDna(FaceMesh, DnaPaths.FaceArchetypeDnaPath))
				{
					if (TSharedPtr<FDNAToSkelMeshMap> FaceMap = MakeShareable(USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(FaceMesh)))
					{
						Fixture.FaceMesh.Reset(FaceMesh);
						Fixture.FaceDnaMap = FaceMap;
					}
				}
			}
		}

		if (bInBody)
		{
			if (USkeletalMesh* BodyMesh = DuplicateObject(Pristine->BodyMesh.Get(), GetTransientPackage()))
			{
				if (IsolateMeshDna(BodyMesh, DnaPaths.BodyArchetypeDnaPath))
				{
					if (TSharedPtr<FDNAToSkelMeshMap> BodyMap = MakeShareable(USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(BodyMesh)))
					{
						Fixture.BodyMesh.Reset(BodyMesh);
						Fixture.BodyDnaMap = BodyMap;
					}
				}
			}
		}

		return Fixture;
	}

	// ------------------------------------------------------------------------
	// Shared test identity configs. Initialize() consumes a UMetaHumanSkeletalMeshEditToolConfig, so
	// the Initialize-path rows need one without any authored config content. Both configs are built
	// from the same resolved MetaHuman content the other fixtures use, once per process, validated
	// before publishing, and rooted for the process lifetime.
	// ------------------------------------------------------------------------

	static UPackage* MakeTestPackage()
	{
		// The plugin mount supplies path context without creating a saved asset.
		const FString PackageName = TEXT("/MetaHumanCharacter/__SkeletalMeshEditToolTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UPackage* Package = CreatePackage(*PackageName);
		Package->SetFlags(RF_Transient);
		return Package;
	}

	static TStrongObjectPtr<UMetaHumanSkeletalMeshEditToolConfig> MakeTestIdentityConfig()
	{
		return TStrongObjectPtr<UMetaHumanSkeletalMeshEditToolConfig>(NewObject<UMetaHumanSkeletalMeshEditToolConfig>(MakeTestPackage(), NAME_None, RF_Transient));
	}

	/**
	 * The loose face model directory ingested into a transient archive asset, once per process: ingest reads the
	 * whole directory, and every test config can share the result. Null if the ingest failed.
	 */
	static UMetaHumanResourceArchiveData* GetSharedTestFaceModel(const FString& InFaceModelPath)
	{
		static bool bIngestAttempted = false;
		static TStrongObjectPtr<UMetaHumanResourceArchiveData> FaceModel;

		if (!bIngestAttempted)
		{
			bIngestAttempted = true;

			UMetaHumanResourceArchiveData* NewFaceModel = NewObject<UMetaHumanResourceArchiveData>(MakeTestPackage(), NAME_None, RF_Transient);
			if (NewFaceModel->IngestDirectory(InFaceModelPath))
			{
				FaceModel.Reset(NewFaceModel);
			}
		}

		return FaceModel.Get();
	}

	static bool ValidateTestConfigDirectory(
		const UMetaHumanSkeletalMeshEditToolConfig& InConfig,
		const FDirectoryPath& InDirectory,
		const FString& InDirectModelPath)
	{
		// Require a BaseDir-relative resolved path for the model loader; reject empty or absolute paths.
		const FString ResolvedPath = InConfig.ResolveDirectory(InDirectory);
		if (ResolvedPath.IsEmpty() || !FPaths::IsRelative(ResolvedPath))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Test identity config '%ls' is unavailable: directory '%ls' resolved to '%ls'; the model resource loader requires a nonempty relative path.",
				*InConfig.GetPathName(), *InDirectory.Path, *ResolvedPath);
			return false;
		}

		// Normalize only for comparison; the solver must receive the original relative path.
		FString ResolvedFullPath = FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir(), ResolvedPath);
		FString DirectFullPath = FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir(), InDirectModelPath);
		FPaths::NormalizeDirectoryName(ResolvedFullPath);
		FPaths::NormalizeDirectoryName(DirectFullPath);
		if (!FPaths::IsSamePath(ResolvedFullPath, DirectFullPath))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Test identity config '%ls' is unavailable: directory '%ls' resolved to '%ls' instead of the direct model directory '%ls'. Check the MetaHumanCharacter plugin mount.",
				*InConfig.GetPathName(), *InDirectory.Path, *ResolvedFullPath, *DirectFullPath);
			return false;
		}
		return true;
	}

	static bool ValidateTestConfigDirectories(
		const UMetaHumanSkeletalMeshEditToolConfig& InConfig,
		const UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams& InModelParams)
	{
		if (InConfig.BodyMode == EMetaHumanIdentityBodyMode::ParametricModel)
		{
			return ValidateTestConfigDirectory(InConfig, InConfig.BodyIdentityModelDir, InModelParams.BodyModelPath)
				&& ValidateTestConfigDirectory(InConfig, InConfig.LegacyBodiesDir, InModelParams.LegacyBodiesPath);
		}
		return true;
	}

	// Loads a loose .dna file into transient UDNA or returns null; caller must retain it because config soft pointers do not
	// prevent GC.
	static UDNA* MakeTransientDna(const FString& InDnaPath)
	{
		UDNA* Dna = NewObject<UDNA>(GetTransientPackage());
		if (!Dna->Init(InDnaPath, FDNAConfig()))
		{
			return nullptr;
		}

		// Match MHC-produced DNA assets: a plain Init keeps the reader in Y-up source space, while the
		// conform extractors read vertex positions as UE space through the legacy-wrapped reader.
		Dna->RestoreLegacyUEMHCCompatibility();
		return Dna;
	}

	// Fills shared face-config fields and returns transient DNA through outputs for caller retention; returns false if
	// either DNA build fails.
	static bool FillTestConfigFaceFields(
		TNotNull<UMetaHumanSkeletalMeshEditToolConfig*> InConfig,
		const UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams& InModelParams,
		USkeletalMesh* InFaceArchetypeMesh,
		UDNA*& OutFaceArchetypeDna,
		UDNA*& OutCombinedBodyDna)
	{
		OutFaceArchetypeDna = MakeTransientDna(InModelParams.FaceArchetypeDnaPath);
		OutCombinedBodyDna = MakeTransientDna(InModelParams.CombinedBodyDnaPath);
		UMetaHumanResourceArchiveData* FaceModel = GetSharedTestFaceModel(InModelParams.FaceModelPath);
		if (!OutFaceArchetypeDna || !OutCombinedBodyDna || !FaceModel)
		{
			return false;
		}

		InConfig->FaceIdentityModel = FaceModel;
		InConfig->FaceArchetypeDna = OutFaceArchetypeDna;
		InConfig->CombinedBodyDna = OutCombinedBodyDna;

		// An empty layout fails validation, so the fixtures declare it explicitly.
		InConfig->HeadFitPartMeshIndices = GetHeadPartDnaMeshIndices();
		InConfig->HeadOrientation = InModelParams.HeadOrientation == EMetaHumanCharacterOrientation::Z_UP
			? EMetaHumanIdentityHeadOrientation::Z_UP
			: EMetaHumanIdentityHeadOrientation::Y_UP;
		InConfig->FaceArchetypeMesh = InFaceArchetypeMesh;
		return true;
	}

	const UMetaHumanSkeletalMeshEditToolConfig* GetSharedTestIdentityConfig()
	{
		// Built at most once per process: the config builds and caches its own solver models, which takes
		// seconds (the same policy as GetSharedIdentityModels).
		static bool bBuildAttempted = false;
		static TStrongObjectPtr<UMetaHumanSkeletalMeshEditToolConfig> SharedConfig;

		// Hold strong references to config and transient inputs; config soft pointers do not prevent GC.
		static TStrongObjectPtr<UDNA> FaceArchetypeDna;
		static TStrongObjectPtr<UDNA> CombinedBodyDna;
		static TStrongObjectPtr<UDNA> BodyArchetypeDna;
		static FWorkingMeshFixture ArchetypeMeshes;

		if (!bBuildAttempted)
		{
			bBuildAttempted = true;

			UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams ModelParams;
			if (!ResolveIdentityModelInitParams(ModelParams))
			{
				return nullptr;
			}

			// Isolated duplicates rather than the pristine meshes themselves: Initialize duplicates the
			// config's archetype meshes per tool WITHOUT re-isolating their DNA, so pointing the config at
			// the shared pristine cache would share one DNA reader between that cache and every initialized
			// tool - the exact contamination MakeWorkingMeshes exists to prevent.
			FWorkingMeshFixture Meshes = MakeWorkingMeshes(/*bInFace*/ true, /*bInBody*/ true);
			if (!Meshes.HasFace() || !Meshes.HasBody())
			{
				return nullptr;
			}

			TStrongObjectPtr<UMetaHumanSkeletalMeshEditToolConfig> Config = MakeTestIdentityConfig();

			UDNA* FaceDna = nullptr;
			UDNA* CombinedDna = nullptr;
			if (!FillTestConfigFaceFields(Config.Get(), ModelParams, Meshes.FaceMesh.Get(), FaceDna, CombinedDna))
			{
				return nullptr;
			}

			UDNA* BodyDna = MakeTransientDna(ModelParams.BodyArchetypeDnaPath);
			if (!BodyDna)
			{
				return nullptr;
			}

			Config->BodyMode = EMetaHumanIdentityBodyMode::ParametricModel;
			Config->BodyIdentityModelDir.Path = Private::BodyModelSubPath;
			Config->LegacyBodiesDir.Path = Private::LegacyBodiesSubPath;
			Config->BodyArchetypeDna = BodyDna;
			Config->BodyArchetypeMesh = Meshes.BodyMesh.Get();

			// Validate before publishing (the shared-fixture policy): prove the config can build its solver
			// models, so a broken input surfaces here rather than as an opaque Initialize failure in every row.
			if (!ValidateTestConfigDirectories(*Config, ModelParams))
			{
				return nullptr;
			}
			const TSharedPtr<UMetaHumanSkeletalMeshEditTool::FIdentityModels> Models = Config->GetOrBuildIdentityModels();
			if (!Models.IsValid() || !Models->Face.IsValid() || !Models->Body.IsValid())
			{
				return nullptr;
			}

			FaceArchetypeDna.Reset(FaceDna);
			CombinedBodyDna.Reset(CombinedDna);
			BodyArchetypeDna.Reset(BodyDna);
			ArchetypeMeshes = MoveTemp(Meshes);
			SharedConfig = MoveTemp(Config);
		}

		return SharedConfig.Get();
	}

	const UMetaHumanSkeletalMeshEditToolConfig* GetSharedFixedBodyTestIdentityConfig()
	{
		// Built at most once per process, for the same reasons as GetSharedTestIdentityConfig above.
		static bool bBuildAttempted = false;
		static TStrongObjectPtr<UMetaHumanSkeletalMeshEditToolConfig> SharedConfig;
		static TStrongObjectPtr<UDNA> FaceArchetypeDna;
		static TStrongObjectPtr<UDNA> CombinedBodyDna;
		static TStrongObjectPtr<USkeletalMesh> CombinedBodyMesh;
		static FWorkingMeshFixture ArchetypeMeshes;

		if (!bBuildAttempted)
		{
			bBuildAttempted = true;

			UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams ModelParams;
			if (!ResolveIdentityModelInitParams(ModelParams))
			{
				return nullptr;
			}

			// Isolated duplicates for the same reason as the parametric config above.
			FWorkingMeshFixture Meshes = MakeWorkingMeshes(/*bInFace*/ true, /*bInBody*/ true);
			if (!Meshes.HasFace() || !Meshes.HasBody())
			{
				return nullptr;
			}

			// The same transient combined body+head mesh the MeshOps neck-adapt fixture builds: LOD0Only
			// pairing only needs body LOD0 + face LOD1, which the archetype meshes have. Initialize's
			// fixed-body branch hard-requires the entry's CombinedMesh (plus a loadable CombinedBodyDna).
			USkeletalMesh* CombinedMesh = FMetaHumanCharacterMeshMerge::MergeHeadAndBody_CreateTransient(
				Meshes.FaceMesh.Get(), Meshes.BodyMesh.Get(), GetTransientPackage(), ELodUpdateOption::LOD0Only);
			if (!CombinedMesh)
			{
				return nullptr;
			}

			TStrongObjectPtr<UMetaHumanSkeletalMeshEditToolConfig> Config = MakeTestIdentityConfig();

			UDNA* FaceDna = nullptr;
			UDNA* CombinedDna = nullptr;
			if (!FillTestConfigFaceFields(Config.Get(), ModelParams, Meshes.FaceMesh.Get(), FaceDna, CombinedDna))
			{
				return nullptr;
			}

			Config->BodyMode = EMetaHumanIdentityBodyMode::FixedMeshSet;

			FMetaHumanIdentityBodyMesh BodyEntry;
			BodyEntry.Name = TEXT("TestFixedBody");
			BodyEntry.DisplayName = INVTEXT("Test Fixed Body");
			BodyEntry.Mesh = Meshes.BodyMesh.Get();
			BodyEntry.CombinedMesh = CombinedMesh;
			Config->BodyMeshSet.Add(MoveTemp(BodyEntry));
			Config->DefaultBodyMesh = TEXT("TestFixedBody");

			// Validate before publishing. In fixed mode a valid result deliberately carries no Body solver,
			// so only the face solver is required here.
			if (!ValidateTestConfigDirectories(*Config, ModelParams))
			{
				return nullptr;
			}
			const TSharedPtr<UMetaHumanSkeletalMeshEditTool::FIdentityModels> Models = Config->GetOrBuildIdentityModels();
			if (!Models.IsValid() || !Models->Face.IsValid())
			{
				return nullptr;
			}

			FaceArchetypeDna.Reset(FaceDna);
			CombinedBodyDna.Reset(CombinedDna);
			CombinedBodyMesh.Reset(CombinedMesh);
			ArchetypeMeshes = MoveTemp(Meshes);
			SharedConfig = MoveTemp(Config);
		}

		return SharedConfig.Get();
	}

	TArray<FVector3f> ReadLodModelVertices(USkeletalMesh* InMesh, int32 InLodIndex)
	{
		TArray<FVector3f> Vertices;
		if (!InMesh)
		{
			return Vertices;
		}

		const FSkeletalMeshModel* Model = InMesh->GetImportedModel();
		if (!Model || !Model->LODModels.IsValidIndex(InLodIndex))
		{
			return Vertices;
		}

		const FSkeletalMeshLODModel& LODModel = Model->LODModels[InLodIndex];
		for (const FSkelMeshSection& Section : LODModel.Sections)
		{
			Vertices.Reserve(Vertices.Num() + Section.SoftVertices.Num());
			for (const FSoftSkinVertex& Vertex : Section.SoftVertices)
			{
				Vertices.Add(Vertex.Position);
			}
		}

		return Vertices;
	}

	TArray<FVector3f> ReadMeshDescriptionVertices(USkeletalMesh* InMesh, int32 InLodIndex)
	{
		TArray<FVector3f> Vertices;
		if (!InMesh || !InMesh->HasMeshDescription(InLodIndex))
		{
			return Vertices;
		}

		const FMeshDescription* Description = InMesh->GetMeshDescription(InLodIndex);
		if (!Description)
		{
			return Vertices;
		}

		FSkeletalMeshConstAttributes Attributes(*Description);
		TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
		Vertices.Reserve(Positions.GetNumElements());
		for (const FVertexID VertexID : Description->Vertices().GetElementIDs())
		{
			Vertices.Add(Positions[VertexID]);
		}
		return Vertices;
	}

	TArray<FTransform> SnapshotRefPose(const USkeletalMesh* InMesh)
	{
		if (!InMesh)
		{
			return {};
		}
		return InMesh->GetRefSkeleton().GetRawRefBonePose();
	}

	bool RefPosesMatch(const TArray<FTransform>& InLhs, const TArray<FTransform>& InRhs, float InTolerance)
	{
		// A bone-count mismatch is never a match. Two empty poses are a double read failure, not
		// sameness (same reasoning as AreBuffersEqual).
		if (InLhs.Num() != InRhs.Num() || InLhs.IsEmpty())
		{
			return false;
		}

		for (int32 BoneIndex = 0; BoneIndex < InLhs.Num(); ++BoneIndex)
		{
			if (!InLhs[BoneIndex].Equals(InRhs[BoneIndex], InTolerance))
			{
				return false;
			}
		}
		return true;
	}

	TArray<FVector3f> ReadMeshDnaVertices(USkeletalMesh* InMesh)
	{
		if (!InMesh)
		{
			return {};
		}
		return ReadDnaLod0Vertices(USkelMeshDNAUtils::GetDNAReader(InMesh));
	}

	FDelegateRecorder::~FDelegateRecorder()
	{
		if (UMetaHumanSkeletalMeshEditTool* Tool = ObservedTool.Get())
		{
			StopObserving(Tool);
		}
	}

	void FDelegateRecorder::Observe(TNotNull<UMetaHumanSkeletalMeshEditTool*> InTool)
	{
		// Unbind live tools before replacing handles because callbacks capture this recorder; destroyed tools already
		// dropped their delegates.	
		if (UMetaHumanSkeletalMeshEditTool* PreviousTool = ObservedTool.Get())
		{
			StopObserving(PreviousTool);
		}

		ObservedTool = InTool;
		FaceStateHandle = InTool->OnFaceStateChanged.AddLambda([this]()
		{
			Events.Add(EEvent::FaceStateChanged);
		});
		BodyStateHandle = InTool->OnBodyStateChanged.AddLambda([this]()
		{
			Events.Add(EEvent::BodyStateChanged);
		});
		FaceMeshHandle = InTool->OnFaceMeshUpdated.AddLambda([this](bool /*bNeedsUpdateComponent*/)
		{
			Events.Add(EEvent::FaceMeshUpdated);
		});
		BodyMeshHandle = InTool->OnBodyMeshUpdated.AddLambda([this](bool /*bNeedsUpdateComponent*/)
		{
			Events.Add(EEvent::BodyMeshUpdated);
		});
		CommittedHandle = InTool->OnCommitted.AddLambda([this](FConstStructView)
		{
			Events.Add(EEvent::Committed);
		});
	}

	void FDelegateRecorder::StopObserving(TNotNull<UMetaHumanSkeletalMeshEditTool*> InTool)
	{
		InTool->OnFaceStateChanged.Remove(FaceStateHandle);
		InTool->OnBodyStateChanged.Remove(BodyStateHandle);
		InTool->OnFaceMeshUpdated.Remove(FaceMeshHandle);
		InTool->OnBodyMeshUpdated.Remove(BodyMeshHandle);
		InTool->OnCommitted.Remove(CommittedHandle);
		FaceStateHandle.Reset();
		BodyStateHandle.Reset();
		FaceMeshHandle.Reset();
		BodyMeshHandle.Reset();
		CommittedHandle.Reset();
		ObservedTool.Reset();
	}

	int32 FDelegateRecorder::CountOf(EEvent InEvent) const
	{
		int32 Count = 0;
		for (EEvent Event : Events)
		{
			if (Event == InEvent)
			{
				++Count;
			}
		}
		return Count;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
