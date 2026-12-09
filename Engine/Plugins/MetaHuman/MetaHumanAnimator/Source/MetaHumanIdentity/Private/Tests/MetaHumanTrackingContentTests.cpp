// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "MetaHumanTrackingContent.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/CameraTypes.h"
#include "Interfaces/IPluginManager.h"
#include "LandmarkConfigIdentityHelper.h"
#include "MetaHumanAuthoringObjects.h"
#include "MetaHumanContourDataVersion.h"
#include "MetaHumanFaceContourTrackerAsset.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "NNEModelData.h"
#include "Nodes/HyprsenseNode.h"
#include "Nodes/HyprsenseSparseNode.h"
#include "Pipeline/PipelineData.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanTrackingContentAssetsTest, "MetaHuman.TrackingContent.AssetsAndCompatibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanTrackingContentAssetsTest::RunTest(const FString& InParameters)
{
	const TSharedPtr<IPlugin> ContentPlugin = IPluginManager::Get().FindPlugin(TEXT(UE_METAHUMAN_TRACKING_CONTENT_PLUGIN_NAME));
	if (!TestTrue(TEXT("Tracking content plugin is enabled"), ContentPlugin.IsValid() && ContentPlugin->IsEnabled()))
	{
		return false;
	}
	UMetaHumanFaceContourTrackerAsset* Tracker = UMetaHumanFaceContourTrackerAsset::LoadDefaultTracker();
	if (!TestNotNull(TEXT("Default tracker remains available in MHA"), Tracker))
	{
		return false;
	}
	const TPair<FString, TSoftObjectPtr<UNNEModelData>> Models[] = {
		{ TEXT("FaceTracker"), Tracker->FullFaceTrackerModelData },
		{ TEXT("LeftBrowWholeFace"), Tracker->BrowsDenseTrackerModelData },
		{ TEXT("LeftEye"), Tracker->EyesDenseTrackerModelData },
		{ TEXT("Lips"), Tracker->MouthDenseTrackerModelData },
		{ TEXT("LipZip"), Tracker->LipzipDenseTrackerModelData },
		{ TEXT("NasolabialNose"), Tracker->NasioLabialsDenseTrackerModelData },
		{ TEXT("Chin"), Tracker->ChinDenseTrackerModelData },
		{ TEXT("Teeth"), Tracker->TeethDenseTrackerModelData },
		{ TEXT("TeethConfidence"), Tracker->TeethConfidenceTrackerModelData }
	};

	// Optional pristine copies let a content migration verify the embedded model bytes, not package headers.
	FString BaselineRoot;
	FParse::Value(FCommandLine::Get(), TEXT("TrackingContentBaseline="), BaselineRoot);
	for (const auto& [Name, ModelReference] : Models)
	{
		const FString ObjectSuffix = TEXT("/GenericTracker/") + Name + TEXT(".") + Name;
		const FString NewPath = TEXT("/" UE_METAHUMAN_TRACKING_CONTENT_PLUGIN_NAME) + ObjectSuffix;
		TestEqual(Name + TEXT(" canonical soft reference"), ModelReference.ToString(), NewPath);
		UNNEModelData* Model = ModelReference.LoadSynchronous();
		if (!TestNotNull(Name + TEXT(" loads from tracking content"), Model))
		{
			continue;
		}
		TestTrue(Name + TEXT(" contains model data"), !Model->GetFileData().IsEmpty());
		const FString OldPath = TEXT("/MetaHuman") + ObjectSuffix;
		TestEqual(Name + TEXT(" old package path redirects"), LoadObject<UNNEModelData>(nullptr, *OldPath), Model);
		FString ResolvedPath = OldPath;
		bool bWasFound = false;
		bool bHasMoved = false;
		FMetaHumanAuthoringObjects::FindObject(ResolvedPath, bWasFound, bHasMoved);
		TestTrue(Name + TEXT(" authoring lookup finds moved model"), bWasFound);
		TestEqual(Name + TEXT(" authoring lookup uses new location"), ResolvedPath, NewPath);

		if (!BaselineRoot.IsEmpty())
		{
			const FString BaselinePath = BaselineRoot / Name + TEXT(".") + Name;
			UNNEModelData* Baseline = LoadObject<UNNEModelData>(nullptr, *BaselinePath);
			if (TestNotNull(Name + TEXT(" pristine baseline loads"), Baseline))
			{
				const TConstArrayView64<uint8> Expected = Baseline->GetFileData();
				const TConstArrayView64<uint8> Actual = Model->GetFileData();
				TestEqual(Name + TEXT(" model format is unchanged"), Model->GetFileType(), Baseline->GetFileType());
				TestTrue(Name + TEXT(" embedded model bytes are unchanged"), Expected.Num() == Actual.Num()
					&& FMemory::Memcmp(Expected.GetData(), Actual.GetData(), Actual.Num()) == 0);
			}
		}
	}
	FString DetectorPath = Tracker->FaceDetectorModelData.ToString();
	const FString OriginalDetectorPath = DetectorPath;
	FMetaHumanAuthoringObjects::FindObject(DetectorPath);
	TestEqual(TEXT("Existing model in another plugin is not rewritten"), DetectorPath, OriginalDetectorPath);
	TestEqual(TEXT("Face detector stays in CoreTech"), DetectorPath, FString(TEXT("/MetaHumanCoreTech/GenericTracker/FaceDetector.FaceDetector")));
	TestTrue(TEXT("Authoring objects are present"), FMetaHumanAuthoringObjects::ArePresent());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanTrackingContentConfigurationTest, "MetaHuman.TrackingContent.ContourConfiguration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanTrackingContentConfigurationTest::RunTest(const FString& InParameters)
{
	// Run in an isolated project with missing configuration to exercise the real constructor failure path.
	if (FParse::Param(FCommandLine::Get(), TEXT("TrackingContentExpectMissingConfiguration")))
	{
		AddExpectedError(TEXT("Unable to load"), EAutomationExpectedErrorFlags::Contains, 1);
		AddExpectedError(TEXT("Failed to load curve data for the outliner"), EAutomationExpectedErrorFlags::Contains, 1);
		FLandmarkConfigIdentityHelper Helper;
		const TSharedPtr<FMarkerDefs> MarkerDefs = Helper.GetMarkerDefs();
		if (!TestTrue(TEXT("Failed configuration leaves valid marker definitions"), MarkerDefs.IsValid()))
		{
			return false;
		}
		TestTrue(TEXT("Failed configuration leaves no partial definitions"), MarkerDefs->CurveDefs.IsEmpty()
			&& MarkerDefs->Landmarks.IsEmpty() && MarkerDefs->GroupNames.IsEmpty()
			&& MarkerDefs->DefaultScreenPoints.IsEmpty() && MarkerDefs->CurveMeshesForMarkers.IsEmpty());
		for (const ECurvePresetType Preset : { ECurvePresetType::Invalid, ECurvePresetType::Identity_NeutralPose,
			ECurvePresetType::Identity_TeethPose, ECurvePresetType::Performance, ECurvePresetType::NeutralPose_NoBrowsNoIris })
		{
			TestTrue(TEXT("Default contour queries safely return empty results"),
				Helper.GetDefaultContourDataFromConfig(FVector2D(1024, 1024), Preset).TrackingContours.IsEmpty());
			TestTrue(TEXT("Group queries safely return empty results"), Helper.GetGroupListForSelectedPreset(Preset).IsEmpty());
			TestTrue(TEXT("Projection queries safely return empty results"), Helper.ProjectPromotedFrameCurvesOnTemplateMesh(
				FMinimalViewInfo(), {}, Preset, FIntRect(0, 0, 1024, 1024)).TrackingContours.IsEmpty());
		}
		return !HasAnyErrors();
	}

	TestFalse(TEXT("Contour version loads from the content plugin"), FMetaHumanContourDataVersion::GetContourDataVersionString().IsEmpty());
	FLandmarkConfigIdentityHelper Helper;
	const FFrameTrackingContourData Contours = Helper.GetDefaultContourDataFromConfig(FVector2D(1024, 1024), ECurvePresetType::Identity_NeutralPose);
	TestTrue(TEXT("Neutral contour preset loads"), Contours.TrackingContours.Contains(TEXT("crv_lip_upper_outer_l")));
	TestTrue(TEXT("Contour groups load"), !Helper.GetGroupListForSelectedPreset(ECurvePresetType::Identity_NeutralPose).IsEmpty());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanTrackingContentModelLoadingTest, "MetaHuman.TrackingContent.ModelLoading",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanTrackingContentModelLoadingTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Pipeline;
	UMetaHumanFaceContourTrackerAsset* DefaultTracker = UMetaHumanFaceContourTrackerAsset::LoadDefaultTracker();
	if (!TestNotNull(TEXT("Default tracker exists"), DefaultTracker))
	{
		return false;
	}
	UMetaHumanFaceContourTrackerAsset* Tracker = DuplicateObject<UMetaHumanFaceContourTrackerAsset>(DefaultTracker, GetTransientPackage());
	Tracker->SetNNEBackend(TEXT("NNERuntimeORTCpu"));
	TestTrue(TEXT("Default tracker creates its CPU models"), Tracker->LoadTrackersSynchronous());
	{
		FHyprsenseManagedNode Dense(TEXT("DenseContentTest"), TEXT("NNERuntimeORTCpu"));
		TestTrue(TEXT("Managed dense tracker initializes from moved models"), Dense.Start(MakeShared<FPipelineData>()));
	}
	{
		FHyprsenseSparseManagedNode Sparse(TEXT("SparseContentTest"), TEXT("NNERuntimeORTCpu"));
		TestTrue(TEXT("Managed sparse tracker initializes from moved models"), Sparse.Start(MakeShared<FPipelineData>()));
	}
	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
