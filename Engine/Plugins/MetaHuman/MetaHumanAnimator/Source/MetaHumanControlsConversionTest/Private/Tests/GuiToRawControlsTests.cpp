// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Interfaces/IPluginManager.h"

#include "GuiToRawControlsUtils.h"
#include "ControlsTestData.h"
#include "MetaHumanConfig.h"
#include "DNAUtils.h"
#include "MetaHumanCommonDataUtils.h"
#include "MetaHumanFaceTrackerInterface.h"
#include "Features/IModularFeatures.h"
#include "DNA.h"


#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FGuiToRawControlsConversionTest, "MetaHuman.ControlsConversion.Gui To Raw Controls Conversion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FGuiToRawControlsConversionTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutBeautifiedNames.Add("Face tracker conversion gui controls");
	OutTestCommands.Add("FaceTracker_InGui");

	OutBeautifiedNames.Add("Face tracker conversion min gui controls");
	OutTestCommands.Add("FaceTracker_InMinGui");

	OutBeautifiedNames.Add("Face tracker conversion max gui controls");
	OutTestCommands.Add("FaceTracker_InMaxGui");

	OutBeautifiedNames.Add("Face tracker conversion half gui controls");
	OutTestCommands.Add("FaceTracker_InHalfGui");

	OutBeautifiedNames.Add("Gui to raw utils gui controls");
	OutTestCommands.Add("GuiToRawUtils_InGui");

	OutBeautifiedNames.Add("Gui to raw utils min gui controls");
	OutTestCommands.Add("GuiToRawUtils_InMinGui");

	OutBeautifiedNames.Add("Gui to raw utils max gui controls");
	OutTestCommands.Add("GuiToRawUtils_InMaxGui");

	OutBeautifiedNames.Add("Gui to raw utils half gui controls");
	OutTestCommands.Add("GuiToRawUtils_InHalfGui");
}

#include "ConversionDataGenerator.h"

bool FGuiToRawControlsConversionTest::RunTest(const FString& InParameters)
{
	FString ConversionType;
	FString GuiControls;
	InParameters.Split("_", &ConversionType, &GuiControls);

	// Get input solve controls and expected rig controls
	TMap<FString, float> InputGuiControls;
	TMap<FString, float> ExpectedRawControls;
	if (GuiControls == "InGui")
	{
		InputGuiControls = SolveControlsTestData::InputSolveControls;
		ExpectedRawControls = SolveControlsTestData::ExpectedRigControls;
	}
	else if (GuiControls == "InMinGui")
	{
		InputGuiControls = MinControlsTestData::InputSolveControls;
		ExpectedRawControls = MinControlsTestData::ExpectedRigControls;
	}
	else if (GuiControls == "InMaxGui")
	{
		InputGuiControls = MaxControlsTestData::InputSolveControls;
		ExpectedRawControls = MaxControlsTestData::ExpectedRigControls;
	}
	else if (GuiControls == "InHalfGui")
	{
		InputGuiControls = ControlsHalfTestData::InputSolveControls;
		ExpectedRawControls = ControlsHalfTestData::ExpectedRigControls;
	}

	// Do conversion
	TMap<FString, float> OutputRawControls;

	if (ConversionType == "FaceTracker")
	{
		const FName& FeatureName = IFaceTrackerNodeImplFactory::GetModularFeatureName();
		UTEST_TRUE("Check modular feature is available", IModularFeatures::Get().IsModularFeatureAvailable(FeatureName))
	
		IFaceTrackerNodeImplFactory& TrackerPostProcessingFactory = IModularFeatures::Get().GetModularFeature<IFaceTrackerNodeImplFactory>(FeatureName);
		TSharedPtr<IFaceTrackerPostProcessingInterface> Tracker = TrackerPostProcessingFactory.CreateFaceTrackerPostProcessingImplementor();
		
		UMetaHumanConfig* DeviceConfig = LoadObject<UMetaHumanConfig>(GetTransientPackage(), TEXT("/" UE_PLUGIN_NAME "/Solver/iphone12.iphone12"));
		check(DeviceConfig);
		
		const FString PathToDNA = FMetaHumanCommonDataUtils::GetFaceDNAFilesystemPath();
		TObjectPtr<UDNA> DNAAsset = ReadDNAAssetFromFile(PathToDNA, GetTransientPackage());
		UTEST_NOT_NULL("DNAAsset should be valid", DNAAsset.Get());

		UTEST_TRUE("Check init post process tracker", Tracker->Init(DeviceConfig->GetSolverTemplateData(), DeviceConfig->GetSolverConfigData()));
		UTEST_TRUE("Check dna load post process tracker", Tracker->LoadDNA(DNAAsset->GetDNAReader(), DeviceConfig->GetSolverHierarchicalDefinitionsData()));

		UTEST_TRUE("Convert solve controls using post processing tracker", Tracker->ConvertUIControlsToRawControls(InputGuiControls, OutputRawControls));
	}
	else if (ConversionType == "GuiToRawUtils")
	{
		OutputRawControls = GuiToRawControlsUtils::ConvertGuiToRawControls(InputGuiControls);
	}


	// Check controls are expected
	UTEST_EQUAL("Number of raw controls match expected", OutputRawControls.Num(), ExpectedRawControls.Num());

	for (const auto& ExpectedControl : ExpectedRawControls)
	{
		const float* RawValue = OutputRawControls.Find(ExpectedControl.Key);
		UTEST_NOT_NULL(FString::Format(TEXT("Raw value found for {0}"), {ExpectedControl.Key}), RawValue);

		if (RawValue)
		{
			UTEST_NEARLY_EQUAL(FString::Format(TEXT("Raw value matches expected for {0}"), {ExpectedControl.Key}), *RawValue, ExpectedControl.Value, KINDA_SMALL_NUMBER);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRawToGuiControlsConversionTest, "MetaHuman.ControlsConversion.Raw To Gui Controls Conversion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRawToGuiControlsConversionTest::RunTest(const FString& InParameters)
{
	// Raw controls produced by the gui to raw conversion are consistent with the rig, so projecting them onto the rig must
	// reproduce them. Compared in raw space because some gui controls cannot be recovered exactly from their raw controls
	// (e.g. gui values beyond the range saturate, and the swallow control produces all zeros at both ends of its range).
	const TArray<TPair<FString, TMap<FString, float>>> InputGuiControlSets =
	{
		{ TEXT("Gui controls"), SolveControlsTestData::InputSolveControls },
		{ TEXT("Min gui controls"), MinControlsTestData::InputSolveControls },
		{ TEXT("Max gui controls"), MaxControlsTestData::InputSolveControls },
		{ TEXT("Half gui controls"), ControlsHalfTestData::InputSolveControls }
	};

	for (const TPair<FString, TMap<FString, float>>& InputGuiControlSet : InputGuiControlSets)
	{
		const TMap<FString, float> RawControls = GuiToRawControlsUtils::ConvertGuiToRawControls(InputGuiControlSet.Value);
		const TMap<FString, float> ProjectedRawControls = GuiToRawControlsUtils::ProjectRawControlsOntoRig(RawControls);

		UTEST_EQUAL(FString::Format(TEXT("Number of projected raw controls match for {0}"), { InputGuiControlSet.Key }), ProjectedRawControls.Num(), RawControls.Num());

		for (const TPair<FString, float>& RawControl : RawControls)
		{
			const float* ProjectedValue = ProjectedRawControls.Find(RawControl.Key);
			UTEST_NOT_NULL(FString::Format(TEXT("Projected raw value found for {0}"), { RawControl.Key }), ProjectedValue);

			if (ProjectedValue)
			{
				UTEST_NEARLY_EQUAL(FString::Format(TEXT("Projected raw value is unchanged for {0} in {1}"), { RawControl.Key, InputGuiControlSet.Key }), *ProjectedValue, RawControl.Value, KINDA_SMALL_NUMBER);
			}
		}
	}

	// Both halves of a split gui control non-zero (as left by smoothing each half independently) are netted
	{
		const TMap<FString, float> RawControls =
		{
			{ TEXT("CTRL_expressions_mouthLipsThinInwardDL"), 0.012369792f },
			{ TEXT("CTRL_expressions_mouthLipsThickInwardDL"), 0.00325520826f }
		};

		const TMap<FString, float> ProjectedRawControls = GuiToRawControlsUtils::ProjectRawControlsOntoRig(RawControls);

		UTEST_EQUAL("Projected keys are those of the input", ProjectedRawControls.Num(), 2);
		UTEST_NEARLY_EQUAL("Positive half is the net", ProjectedRawControls.FindRef(TEXT("CTRL_expressions_mouthLipsThinInwardDL")), 0.012369792f - 0.00325520826f, KINDA_SMALL_NUMBER);
		UTEST_NEARLY_EQUAL("Negative half is zero", ProjectedRawControls.FindRef(TEXT("CTRL_expressions_mouthLipsThickInwardDL")), 0.0f, KINDA_SMALL_NUMBER);

		// Where the net is negative it moves to the negative half
		const TMap<FString, float> NegativeRawControls =
		{
			{ TEXT("CTRL_expressions_mouthLipsThinInwardDL"), 0.00325520826f },
			{ TEXT("CTRL_expressions_mouthLipsThickInwardDL"), 0.012369792f }
		};

		const TMap<FString, float> ProjectedNegativeRawControls = GuiToRawControlsUtils::ProjectRawControlsOntoRig(NegativeRawControls);

		UTEST_NEARLY_EQUAL("Positive half is zero for a negative net", ProjectedNegativeRawControls.FindRef(TEXT("CTRL_expressions_mouthLipsThinInwardDL")), 0.0f, KINDA_SMALL_NUMBER);
		UTEST_NEARLY_EQUAL("Negative half is the net", ProjectedNegativeRawControls.FindRef(TEXT("CTRL_expressions_mouthLipsThickInwardDL")), 0.012369792f - 0.00325520826f, KINDA_SMALL_NUMBER);
	}

	// Values outside the control's range are clamped
	{
		const TMap<FString, float> RawControls =
		{
			{ TEXT("CTRL_expressions_browDownL"), 1.25f },
			{ TEXT("CTRL_expressions_jawOpen"), -0.01f }
		};

		const TMap<FString, float> ProjectedRawControls = GuiToRawControlsUtils::ProjectRawControlsOntoRig(RawControls);

		UTEST_NEARLY_EQUAL("Value above range is clamped", ProjectedRawControls.FindRef(TEXT("CTRL_expressions_browDownL")), 1.0f, KINDA_SMALL_NUMBER);
		UTEST_NEARLY_EQUAL("Value below range is clamped", ProjectedRawControls.FindRef(TEXT("CTRL_expressions_jawOpen")), 0.0f, KINDA_SMALL_NUMBER);
	}

	// Gui controls that blend several raw controls (the multi-phase sticky lips and swallow controls) are recovered
	{
		const TArray<FString> BlendGuiControlNames = { TEXT("CTRL_L_mouth_lipSticky.ty"), TEXT("CTRL_R_mouth_lipSticky.ty"), TEXT("CTRL_C_neck_swallow.ty") };

		for (const FString& BlendGuiControlName : BlendGuiControlNames)
		{
			// The swallow control produces all zero raw controls at 1.0, the same as at 0.0, so values are recovered below 1.0
			for (int32 Step = 0; Step < 20; ++Step)
			{
				const float GuiValue = Step * 0.05f;
				TMap<FString, float> GuiControls;
				GuiControls.Add(BlendGuiControlName, GuiValue);

				const TMap<FString, float> RawControls = GuiToRawControlsUtils::ConvertGuiToRawControls(GuiControls);
				const TMap<FString, float> RecoveredGuiControls = GuiToRawControlsUtils::ConvertRawToGuiControls(RawControls);

				UTEST_EQUAL("A value is returned for every gui control", RecoveredGuiControls.Num(), 174);
				UTEST_NEARLY_EQUAL(FString::Format(TEXT("Gui value is recovered for {0} at {1}"), { BlendGuiControlName, GuiValue }), RecoveredGuiControls.FindRef(BlendGuiControlName), GuiValue, 1e-4f);
			}
		}
	}

	// Keys that are not rig controls are returned unchanged
	{
		const TMap<FString, float> RawControls = { { TEXT("NotARigControl"), 3.0f } };
		const TMap<FString, float> ProjectedRawControls = GuiToRawControlsUtils::ProjectRawControlsOntoRig(RawControls);

		UTEST_EQUAL("Unknown key count is unchanged", ProjectedRawControls.Num(), 1);
		UTEST_NEARLY_EQUAL("Unknown key value is unchanged", ProjectedRawControls.FindRef(TEXT("NotARigControl")), 3.0f, KINDA_SMALL_NUMBER);
	}

	return true;
}

#endif