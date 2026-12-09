// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "MetaHumanPerformance.h"
#include "MetaHumanPerformanceExportUtils.h"
#include "MetaHumanPerformanceLog.h"
#include "CaptureData.h"
#include "CameraCalibration.h"

#include "CoreGlobals.h"
#include "Misc/ScopedCVar.h"
#include "UObject/StrongObjectPtr.h"
#include "Tests/AutomationEditorCommon.h"
#include "Misc/ScopeExit.h"
#include "HAL/PlatformTime.h"

#include "Animation/Skeleton.h"
#include "Animation/AnimSequence.h"
#include "Animation/IAnimationSequenceCompiler.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimData/AttributeIdentifier.h"
#include "Animation/AttributeCurve.h"
#include "Animation/BuiltInAttributeTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MetaHuman::Private
{
// Extracts the float value the writer writes for one of the seven pose-attribute suffixes, matching
// the writer's encoding: index 0-2 = translation Tx/Ty/Tz, index 3-6 = rotation quaternion Qx/Qy/Qz/Qw.
static float ExpectedPoseComponent(const FTransform& InTransform, int32 InComponentIndex)
{
	const FVector Location = InTransform.GetLocation();
	const FQuat Rotation = InTransform.GetRotation();

	switch (InComponentIndex)
	{
		case 0:
			return static_cast<float>(Location.X);
		case 1:
			return static_cast<float>(Location.Y);
		case 2:
			return static_cast<float>(Location.Z);
		case 3:
			return static_cast<float>(Rotation.X);
		case 4:
			return static_cast<float>(Rotation.Y);
		case 5:
			return static_cast<float>(Rotation.Z);
		case 6:
			return static_cast<float>(Rotation.W);
		default:
			checkNoEntry();
			return 0.0f;
	}
}

// Builds a minimal but valid tracker-node camera model: a named camera with a known extrinsic and
// sane (non-zero) intrinsics - enough for ConvertFromTrackerNodeCameraModels to create a lens file
// whose ConvertToTrackerNodeCameraModels round-trip recovers the extrinsic verbatim.
static FCameraCalibration MakeVideoCalibration(const FString& InCameraId, const FMatrix& InTransformOpenCV)
{
	FCameraCalibration Calibration;
	Calibration.CameraId = InCameraId;
	Calibration.CameraType = FCameraCalibration::Video;
	Calibration.ImageSize = FVector2D(1920.0, 1080.0);
	Calibration.FocalLengthNormalized = FVector2D(0.8, 1.4);
	Calibration.PrincipalPointNormalized = FVector2D(0.5, 0.5);
	Calibration.Transform = InTransformOpenCV;
	return Calibration;
}

static void DiscardExportedAnimSequence(UAnimSequence* InAnimSequence)
{
	if (!InAnimSequence)
	{
		return;
	}

	// Finish any in-flight async compression first, otherwise the delete's GC can race it.
	UE::Anim::IAnimSequenceCompilingManager::FinishCompilation(MakeArrayView(&InAnimSequence, 1));

	FAutomationEditorCommonUtils::NullReferencesToObject(InAnimSequence);
	InAnimSequence->ClearFlags(RF_Public | RF_Standalone);
	InAnimSequence->RemoveFromRoot();
	InAnimSequence->MarkAsGarbage();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
}
}

// Contract test for the camera-relative head pose channels.
// With the mh.Performance.ExportCameraRelativeHeadPose cvar enabled, the export must write exactly the 14 float
// attributes on the root bone - Head_/Camera_InRefCameraSpace_{Tx,Ty,Tz,Qx,Qy,Qz,Qw} - the head channel keyed per
// solved frame with the verbatim FrameAnimData.Pose, the camera channel a single key at t=0. This pins
// the channel names, the 7-float (translation cm + quaternion) encoding and its component order, and
// the keying cadence. Distinct non-trivial poses make the value checks sensitive to a units or
// quaternion-order regression, not just a structural one. It does NOT cover the FBX round-trip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanPerformanceCameraRelativeHeadPoseTest, "MetaHuman.Performance.Export Camera-Relative Head Pose", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanPerformanceCameraRelativeHeadPoseTest::RunTest(const FString& InParameters)
{
	USkeleton* FaceArchetypeSkeleton = LoadObject<USkeleton>(GetTransientPackage(), TEXT("/Script/Engine.Skeleton'/" UE_PLUGIN_NAME "/IdentityTemplate/Face_Archetype_Skeleton.Face_Archetype_Skeleton'"));
	UTEST_NOT_NULL("Face_Archetype_Skeleton should be valid", FaceArchetypeSkeleton);

	const TStrongObjectPtr<UMetaHumanPerformance> Performance{ NewObject<UMetaHumanPerformance>(GetTransientPackage(), NAME_None, RF_Transient) };
	UTEST_NOT_NULL("Failed to create Performance object", Performance.Get());

	constexpr int32 NumFrames = 8;
	Performance->StartFrameToProcess = 0;
	Performance->EndFrameToProcess = NumFrames;
	Performance->AnimationData.AddDefaulted(NumFrames);

	// A distinct, non-trivial head pose per frame, retained as the reference to compare the exported
	// head channel against.
	TArray<FTransform> ReferenceHeadPoses;
	ReferenceHeadPoses.Reserve(NumFrames);

	for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
	{
		const double FrameScale = static_cast<double>(FrameIndex + 1);

		FFrameAnimationData FrameData;
		FrameData.Pose.SetLocation(FVector(FrameScale, -2.0 * FrameScale, 3.0 * FrameScale));
		FrameData.Pose.SetRotation(FRotator(5.0 * FrameScale, 10.0 * FrameScale, -7.0 * FrameScale).Quaternion());
		FrameData.Pose.SetScale3D(FVector(1.0));

		// Populate the CTRL_ curves so the frame reports face data; the per-frame head key write sits
		// behind the ContainsData(Face) early-out in RecordAnimationSequence.
		FaceArchetypeSkeleton->ForEachCurveMetaData([&FrameData](const FName& InCurveName, const FCurveMetaData&)
			{
				const FString CurveNameStr = InCurveName.ToString();
				if (CurveNameStr.StartsWith(TEXT("CTRL_")))
				{
					FrameData.AnimationData.FindOrAdd(CurveNameStr) = 0.0f;
				}
			});

		ReferenceHeadPoses.Add(FrameData.Pose);
		Performance->AnimationData[FrameIndex] = MoveTemp(FrameData);
	}

	const TStrongObjectPtr<UMetaHumanPerformanceExportAnimationSettings> ExportAnimSettings{ NewObject<UMetaHumanPerformanceExportAnimationSettings>() };
	ExportAnimSettings->bAutoSaveAnimSequence = false;
	ExportAnimSettings->bShowExportDialog = false;
	ExportAnimSettings->TargetSkeletonOrSkeletalMesh = FaceArchetypeSkeleton;
	ExportAnimSettings->ExportRange = EPerformanceExportRange::ProcessingRange;
	ExportAnimSettings->bExportFace = true;

	const FScopedCVar<bool> ScopedHeadPoseExportEnabled(TEXT("mh.Performance.ExportCameraRelativeHeadPose"), true);

	// No footage capture data is configured, so the camera pose deliberately falls back to identity and
	// the resolver warns about it exactly once. Declare the warning as expected: it is the intended path
	// (a real footage-less export warns in production), and asserting occurrence == 1 also proves the
	// fallback branch actually ran rather than the test silently taking some other route.
	AddExpectedMessagePlain(TEXT("the performance has no footage capture data; falling back to identity for Camera_InRefCameraSpace"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	UAnimSequence* ExportedAnimSequence = UMetaHumanPerformanceExportUtils::ExportAnimationSequence(Performance.Get(), ExportAnimSettings.Get());
	UTEST_NOT_NULL("Exported Animation Sequence", ExportedAnimSequence);

	ON_SCOPE_EXIT
	{
		UE::MetaHuman::Private::DiscardExportedAnimSequence(ExportedAnimSequence);
	};

	const FName ExpectedRootBoneName = FaceArchetypeSkeleton->GetReferenceSkeleton().GetBoneName(0);
	const TCHAR* Suffixes[] = { TEXT("Tx"), TEXT("Ty"), TEXT("Tz"), TEXT("Qx"), TEXT("Qy"), TEXT("Qz"), TEXT("Qw") };
	constexpr float Tolerance = 1.0e-4f;

	// Index the exported *_InRefCameraSpace_* attributes by name and confirm there are exactly 14
	// (7 per channel, nothing extra, nothing missing).
	TMap<FName, const FAnimatedBoneAttribute*> AttributesByName;
	int32 InRefCameraSpaceCount = 0;

	for (const FAnimatedBoneAttribute& Attribute : ExportedAnimSequence->GetDataModel()->GetAttributes())
	{
		if (Attribute.Identifier.GetName().ToString().Contains(TEXT("_InRefCameraSpace_")))
		{
			++InRefCameraSpaceCount;
			AttributesByName.Add(Attribute.Identifier.GetName(), &Attribute);
		}
	}

	UTEST_EQUAL("Number of *_InRefCameraSpace_* attributes", InRefCameraSpaceCount, 14);

	// Camera channel: no footage was configured, so the pose resolves to identity, keyed once at t=0.
	for (int32 ComponentIndex = 0; ComponentIndex < UE_ARRAY_COUNT(Suffixes); ++ComponentIndex)
	{
		const FName AttrName(*(FString(TEXT("Camera_InRefCameraSpace_")) + Suffixes[ComponentIndex]));
		const FAnimatedBoneAttribute* const* Found = AttributesByName.Find(AttrName);
		UTEST_NOT_NULL(*FString::Printf(TEXT("Attribute %s exists"), *AttrName.ToString()), Found);
		const FAnimatedBoneAttribute& Attribute = **Found;

		UTEST_EQUAL(*FString::Printf(TEXT("%s bone"), *AttrName.ToString()), Attribute.Identifier.GetBoneName(), ExpectedRootBoneName);
		UTEST_EQUAL(*FString::Printf(TEXT("%s type"), *AttrName.ToString()), Attribute.Identifier.GetType(), FFloatAnimationAttribute::StaticStruct());

		const TArray<FAttributeKey> Keys = Attribute.Curve.GetCopyOfKeys();
		UTEST_EQUAL(*FString::Printf(TEXT("%s key count"), *AttrName.ToString()), Keys.Num(), 1);

		UTEST_NEARLY_EQUAL(*FString::Printf(TEXT("%s key time"), *AttrName.ToString()), Keys[0].Time, 0.0f, Tolerance);
		const float Value = Attribute.Curve.Evaluate<FFloatAnimationAttribute>(Keys[0].Time).Value;
		const float Expected = UE::MetaHuman::Private::ExpectedPoseComponent(FTransform::Identity, ComponentIndex);
		UTEST_NEARLY_EQUAL(*FString::Printf(TEXT("%s value"), *AttrName.ToString()), Value, Expected, Tolerance);
	}

	const FFrameRate FrameRate = Performance->GetFrameRate();

	// Head channel: keyed on every solved frame with the verbatim FrameAnimData.Pose.
	for (int32 ComponentIndex = 0; ComponentIndex < UE_ARRAY_COUNT(Suffixes); ++ComponentIndex)
	{
		const FName AttrName(*(FString(TEXT("Head_InRefCameraSpace_")) + Suffixes[ComponentIndex]));
		const FAnimatedBoneAttribute* const* Found = AttributesByName.Find(AttrName);
		UTEST_NOT_NULL(*FString::Printf(TEXT("Attribute %s exists"), *AttrName.ToString()), Found);
		const FAnimatedBoneAttribute& Attribute = **Found;

		UTEST_EQUAL(*FString::Printf(TEXT("%s bone"), *AttrName.ToString()), Attribute.Identifier.GetBoneName(), ExpectedRootBoneName);
		UTEST_EQUAL(*FString::Printf(TEXT("%s type"), *AttrName.ToString()), Attribute.Identifier.GetType(), FFloatAnimationAttribute::StaticStruct());

		const TArray<FAttributeKey> Keys = Attribute.Curve.GetCopyOfKeys();
		UTEST_EQUAL(*FString::Printf(TEXT("%s key count"), *AttrName.ToString()), Keys.Num(), NumFrames);

		for (int32 FrameIndex = 0; FrameIndex < Keys.Num(); ++FrameIndex)
		{
			const float ExpectedTime = static_cast<float>(FrameIndex / FrameRate.AsDecimal());
			UTEST_NEARLY_EQUAL(*FString::Printf(TEXT("%s key %d time"), *AttrName.ToString(), FrameIndex), Keys[FrameIndex].Time, ExpectedTime, Tolerance);

			const float Value = Attribute.Curve.Evaluate<FFloatAnimationAttribute>(Keys[FrameIndex].Time).Value;
			const float Expected = UE::MetaHuman::Private::ExpectedPoseComponent(ReferenceHeadPoses[FrameIndex], ComponentIndex);
			UTEST_NEARLY_EQUAL(*FString::Printf(TEXT("%s key %d value"), *AttrName.ToString(), FrameIndex), Value, Expected, Tolerance);
		}
	}

	return true;
}

// Exercises the camera-resolution path (ResolveCameraPoseInReferenceFrame) with a real two-camera
// calibration, which the sibling test above does not (it configures no footage, so the camera falls
// back to identity). A "ref" camera at identity and an "other" camera at a known extrinsic prove: the
// resolution is driven by the selected camera NAME (not a hardcoded index), and the OpenCV->UE + inv
// math produces the expected pose. The expected value is hand-derived, not computed through the code's
// own conversion functions, so the assertion is independent of the code under test.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanPerformanceCameraRelativeHeadPoseResolutionTest, "MetaHuman.Performance.Export Camera-Relative Head Pose Camera Resolution", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanPerformanceCameraRelativeHeadPoseResolutionTest::RunTest(const FString& InParameters)
{
	USkeleton* FaceArchetypeSkeleton = LoadObject<USkeleton>(GetTransientPackage(), TEXT("/Script/Engine.Skeleton'/" UE_PLUGIN_NAME "/IdentityTemplate/Face_Archetype_Skeleton.Face_Archetype_Skeleton'"));
	UTEST_NOT_NULL("Face_Archetype_Skeleton should be valid", FaceArchetypeSkeleton);

	const TStrongObjectPtr<UMetaHumanPerformance> Performance{ NewObject<UMetaHumanPerformance>(GetTransientPackage(), NAME_None, RF_Transient) };
	UTEST_NOT_NULL("Failed to create Performance object", Performance.Get());

	constexpr int32 NumFrames = 4;
	Performance->StartFrameToProcess = 0;
	Performance->EndFrameToProcess = NumFrames;
	Performance->AnimationData.AddDefaulted(NumFrames);

	for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
	{
		FFrameAnimationData FrameData;
		FrameData.Pose.SetLocation(FVector(static_cast<double>(FrameIndex + 1)));
		FrameData.Pose.SetRotation(FQuat::Identity);
		FrameData.Pose.SetScale3D(FVector(1.0));

		FaceArchetypeSkeleton->ForEachCurveMetaData(
			[&FrameData](const FName& InCurveName, const FCurveMetaData&)
			{
				const FString CurveNameStr = InCurveName.ToString();
				if (CurveNameStr.StartsWith(TEXT("CTRL_")))
				{
					FrameData.AnimationData.FindOrAdd(CurveNameStr) = 0.0f;
				}
			}
		);

		Performance->AnimationData[FrameIndex] = MoveTemp(FrameData);
	}

	// Two-camera rig: "ref" at identity, "other" at a known pure translation in the OpenCV frame.
	// ConvertFrom/ToTrackerNodeCameraModels are exact inverses, so the resolver sees "other"'s
	// extrinsic verbatim and computes ConvertOpenCVToUnreal(inv(extrinsic)).
	const FVector OtherTranslationOpenCV(10.0, 20.0, 30.0);
	TArray<FCameraCalibration> Models;
	Models.Add(UE::MetaHuman::Private::MakeVideoCalibration(TEXT("ref"), FMatrix::Identity));
	Models.Add(UE::MetaHuman::Private::MakeVideoCalibration(TEXT("other"), FTranslationMatrix(OtherTranslationOpenCV)));

	// Give the calibration a named outer under the transient root rather than the transient package
	// itself. CreateLensFileForCalibration builds the lens file's package path as
	// "<calibration package>/../<lens name>": from GetTransientPackage() (path "/Engine/Transient")
	// that collapses to "/Engine/<lens name>", a real content mount, so the lens file registers as a
	// genuine asset and its AssetRegistry add broadcast crashes an editor subsystem in headless runs.
	// A named transient outer keeps the collapsed path inside "/Engine/Transient/", so nothing is
	// registered.
	UPackage* TransientOuter = CreatePackage(TEXT("/Engine/Transient/CameraRelativeHeadPoseExportTest"));
	const TStrongObjectPtr<UCameraCalibration> Calibration{ NewObject<UCameraCalibration>(TransientOuter) };

	constexpr bool bUsingUnrealCoordinateSystem = false;
	Calibration->ConvertFromTrackerNodeCameraModels(Models, bUsingUnrealCoordinateSystem);

	const TStrongObjectPtr<UFootageCaptureData> Footage{ NewObject<UFootageCaptureData>(TransientOuter) };
	Footage->CameraCalibrations.Add(Calibration.Get());
	Performance->FootageCaptureData = Footage.Get();

	const TStrongObjectPtr<UMetaHumanPerformanceExportAnimationSettings> ExportAnimSettings{ NewObject<UMetaHumanPerformanceExportAnimationSettings>() };
	ExportAnimSettings->bAutoSaveAnimSequence = false;
	ExportAnimSettings->bShowExportDialog = false;
	ExportAnimSettings->TargetSkeletonOrSkeletalMesh = FaceArchetypeSkeleton;
	ExportAnimSettings->ExportRange = EPerformanceExportRange::ProcessingRange;
	ExportAnimSettings->bExportFace = true;

	const FScopedCVar<bool> ScopedHeadPoseExportEnabled(TEXT("mh.Performance.ExportCameraRelativeHeadPose"), true);

	const TCHAR* Suffixes[] = { TEXT("Tx"), TEXT("Ty"), TEXT("Tz"), TEXT("Qx"), TEXT("Qy"), TEXT("Qz"), TEXT("Qw") };
	constexpr float Tolerance = 1.0e-4f;

	// Reads the seven Camera_InRefCameraSpace_* single-key values (keyed at t=0) from an export.
	auto ReadCameraChannel = [&Suffixes](const UAnimSequence* InAnimSequence, TArray<float>& OutValues)
		{
			OutValues.Reset();
			for (int32 ComponentIndex = 0; ComponentIndex < UE_ARRAY_COUNT(Suffixes); ++ComponentIndex)
			{
				const FName AttrName(*(FString(TEXT("Camera_InRefCameraSpace_")) + Suffixes[ComponentIndex]));
				for (const FAnimatedBoneAttribute& Attribute : InAnimSequence->GetDataModel()->GetAttributes())
				{
					if (Attribute.Identifier.GetName() == AttrName)
					{
						OutValues.Add(Attribute.Curve.Evaluate<FFloatAnimationAttribute>(0.0f).Value);
						break;
					}
				}
			}
		};

	// Hand-derived expected camera pose when "other" is selected:
	//   camera = ConvertOpenCVToUnreal(inv(T(t))), with t = (10, 20, 30), identity rotation.
	//   inv(T(t)) = T(-t); ConvertOpenCVToUnreal maps a vector (x, y, z) -> (z, x, -y).
	//   => translation (-t.Z, -t.X, t.Y) = (-30, -10, 20), rotation identity.
	// Typed as literals computed by hand from the axis mapping - NOT via ConvertOpenCVToUnreal - so
	// this is independent of the code under test.
	const float ExpectedOther[] = { -30.0f, -10.0f, 20.0f, 0.0f, 0.0f, 0.0f, 1.0f };
	const float ExpectedRef[] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };

	// Each export's asset is discarded at the end of its own block. A GC triggered by that teardown is
	// safe because the fixtures above are GC-rooted (TStrongObjectPtr), so the two exports need no
	// batched-teardown ordering.

	// Selecting the non-reference camera must resolve to its inter-eye pose.
	{
		Performance->Camera = TEXT("other");
		// ExportAnimationSequence writes the resolved PackagePath and AssetName of the asset it creates
		// back into the settings object, so the second export below would otherwise carry this export's
		// name and collide with (or silently reuse) this asset. Set both fresh before EACH export.
		ExportAnimSettings->PackagePath = TEXT("/Engine/Transient");
		ExportAnimSettings->AssetName = TEXT("CameraRelativeHeadPose_Other");

		UAnimSequence* ExportedAnimSequence = UMetaHumanPerformanceExportUtils::ExportAnimationSequence(Performance.Get(), ExportAnimSettings.Get());
		UTEST_NOT_NULL("Exported Animation Sequence (other camera)", ExportedAnimSequence);

		ON_SCOPE_EXIT
		{
			UE::MetaHuman::Private::DiscardExportedAnimSequence(ExportedAnimSequence);
		};

		TArray<float> CameraValues;
		ReadCameraChannel(ExportedAnimSequence, CameraValues);
		UTEST_EQUAL("Camera channel component count (other)", CameraValues.Num(), static_cast<int32>(UE_ARRAY_COUNT(Suffixes)));

		// Guard against a vacuous pass: 'other' must resolve to a non-identity pose (non-zero translation).
		const bool bNonIdentity = !FMath::IsNearlyZero(CameraValues[0]) || !FMath::IsNearlyZero(CameraValues[1]) || !FMath::IsNearlyZero(CameraValues[2]);
		UTEST_TRUE("Selected non-reference camera resolves to a non-identity pose", bNonIdentity);

		for (int32 ComponentIndex = 0; ComponentIndex < CameraValues.Num(); ++ComponentIndex)
		{
			UTEST_NEARLY_EQUAL(*FString::Printf(TEXT("Camera_%s (other)"), Suffixes[ComponentIndex]), CameraValues[ComponentIndex], ExpectedOther[ComponentIndex], Tolerance);
		}
	}

	// Selecting the reference camera (identity extrinsic) must resolve to identity - so the resolution
	// is driven by the selected camera name, not a hardcoded index.
	{
		Performance->Camera = TEXT("ref");
		ExportAnimSettings->PackagePath = TEXT("/Engine/Transient");
		ExportAnimSettings->AssetName = TEXT("CameraRelativeHeadPose_Ref");

		UAnimSequence* ExportedAnimSequence = UMetaHumanPerformanceExportUtils::ExportAnimationSequence(Performance.Get(), ExportAnimSettings.Get());
		UTEST_NOT_NULL("Exported Animation Sequence (ref camera)", ExportedAnimSequence);

		ON_SCOPE_EXIT
		{
			UE::MetaHuman::Private::DiscardExportedAnimSequence(ExportedAnimSequence);
		};

		TArray<float> CameraValues;
		ReadCameraChannel(ExportedAnimSequence, CameraValues);
		UTEST_EQUAL("Camera channel component count (ref)", CameraValues.Num(), static_cast<int32>(UE_ARRAY_COUNT(Suffixes)));

		for (int32 ComponentIndex = 0; ComponentIndex < CameraValues.Num(); ++ComponentIndex)
		{
			UTEST_NEARLY_EQUAL(*FString::Printf(TEXT("Camera_%s (ref)"), Suffixes[ComponentIndex]), CameraValues[ComponentIndex], ExpectedRef[ComponentIndex], Tolerance);
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
