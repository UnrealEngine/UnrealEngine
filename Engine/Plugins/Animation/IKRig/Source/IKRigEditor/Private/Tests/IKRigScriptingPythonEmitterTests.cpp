// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryModule.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

#include "RetargetEditor/IKRetargeterController.h"
#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetProfile.h"
#include "Retargeter/RetargetOps/FilterBoneOp.h"
#include "Retargeter/RetargetOps/FKChainsOp.h"
#include "Retargeter/RetargetOps/IKChainsOp.h"
#include "Retargeter/RetargetOps/PelvisMotionOp.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "Retargeter/RetargetOps/WeaponGoalsOp.h"
#include "Rig/IKRigDefinition.h"
#include "Rig/Solvers/IKRigFullBodyIK.h"
#include "Rig/Solvers/IKRigLimbSolver.h"
#include "RigEditor/IKRigController.h"
#include "RigEditor/IKRigPythonEmitter.h"

#include "IKRigScriptingTestUtils.h"

// These tests cover UIKRigPythonEmitter: the scripts it generates rebuild an IK Rig or an IK Retargeter through the script API, the comparisons
// find the differences between two assets, and the settings the script API cannot set are reported. The round trips run the generated script
// through the Python plugin, creating the new asset in a folder of the test mount, and release it at the end. Nothing is saved.

// the emitter is marked UE_EXPERIMENTAL, and these tests call it on purpose
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace UE::IKRigEditor::Tests::PythonEmitter
{
	static const TCHAR* const RebuildFolder = TEXT("/IKRigScriptingTests/PythonEmitter");

	// The refusals log a warning for native callers and raise a script error. Registered as expected so the tests also pass where log warnings
	// are errors. The patterns also apply to the text of a failed assertion, so do not quote a raised message in one.
	inline void ExpectEmitterRefusalWarnings(FAutomationTestBase& Test)
	{
		static const TCHAR* const Warnings[] =
		{
			TEXT("GenerateIKRigPythonCommands: "), TEXT("GetIKRigUnsettableFields: "), TEXT("GenerateRetargeterPythonCommands: "),
			TEXT("GetRetargeterUnsettableFields: "), TEXT("CompareIKRigs: "), TEXT("CompareRetargeters: "),
		};
		for (const TCHAR* Warning : Warnings)
		{
			Test.AddExpectedMessagePlain(Warning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		}
	}

	// Whether Python is initialized and runs a command when it is given one. The "py" command of a Python plugin that is loaded but not yet
	// initialized is queued and run later, so the round trips only run once this is true. This asks the plugin itself (its script library's
	// IsPythonInitialized), by reflection, since this module does not depend on the plugin.
	inline bool IsPythonInitialized()
	{
		const UClass* Library = FindObject<UClass>(nullptr, TEXT("/Script/PythonScriptPlugin.PythonScriptLibrary"));
		UFunction* Query = Library ? Library->FindFunctionByName(TEXT("IsPythonInitialized")) : nullptr;
		const FBoolProperty* Result = Query ? CastField<FBoolProperty>(Query->GetReturnProperty()) : nullptr;
		UObject* LibraryDefaults = Library ? Library->GetDefaultObject() : nullptr;
		if (!Query || !Result || !LibraryDefaults || Query->ParmsSize <= 0)
		{
			return false;
		}
		TArray<uint8> Parameters;
		Parameters.SetNumZeroed(Query->ParmsSize);
		LibraryDefaults->ProcessEvent(Query, Parameters.GetData());
		return Result->GetPropertyValue_InContainer(Parameters.GetData());
	}

	inline void NotePythonNotInitialized(FAutomationTestBase& Test)
	{
		Test.AddInfo(TEXT("Python is not initialized, so the generated script was not run and the round trip was not compared."));
	}

	// A unique asset name, so a test run never meets an asset of an earlier one.
	inline FString MakeAssetName(const TCHAR* InPrefix)
	{
		return FString::Printf(TEXT("%s_%s"), InPrefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	}

	// The result of running a generated script: whether it ran, and the exception it raised ("<type>: <message>", empty if none).
	struct FScriptRun
	{
		bool bRan = false;
		FString Raised;
	};

	// Runs the script, from a file in the automation transient folder, through the Python plugin's "py" command and a runner that catches what
	// the script raises (so a script that raises is a test result, not a logged error). Only runs once Python is initialized, when "py" runs the
	// file before it returns; the files are deleted only after the runner has written its result.
	inline FScriptRun RunPythonScript(const TArray<FString>& InLines, const FString& InFileName)
	{
		FScriptRun Run;
		if (!GEngine || !IsPythonInitialized())
		{
			return Run;
		}
		const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("IKRigPythonEmitter"));
		IFileManager::Get().MakeDirectory(*Directory, true);
		const FString ScriptPath = Directory / InFileName + TEXT(".py");
		const FString RunnerPath = Directory / InFileName + TEXT("_run.py");
		const FString ResultPath = Directory / InFileName + TEXT(".txt");
		// the paths go into ordinary (not raw) Python string literals, escaped, so a folder name with a quote or a backslash still works
		const auto ToPythonLiteral = [](const FString& InPath)
		{
			return InPath.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("'"), TEXT("\\'"));
		};
		const FString Runner = FString::Printf(TEXT("import runpy\ntry:\n    runpy.run_path('%s', run_name='__main__')\n    raised = ''\nexcept Exception as error:\n    raised = '%%s: %%s' %% (type(error).__name__, error)\nwith open('%s', 'w', encoding='utf-8') as result:\n    result.write(raised)\n"),
			*ToPythonLiteral(ScriptPath), *ToPythonLiteral(ResultPath));
		if (FFileHelper::SaveStringToFile(FString::Join(InLines, TEXT("\n")), *ScriptPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			&& FFileHelper::SaveStringToFile(Runner, *RunnerPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			GEngine->Exec(nullptr, *FString::Printf(TEXT("py \"%s\""), *RunnerPath));
			Run.bRan = FFileHelper::LoadFileToString(Run.Raised, *ResultPath);
		}
		if (Run.bRan)
		{
			IFileManager::Get().Delete(*ScriptPath);
			IFileManager::Get().Delete(*RunnerPath);
			IFileManager::Get().Delete(*ResultPath);
		}
		return Run;
	}

	template<typename AssetType>
	AssetType* FindRebuiltAsset(const FString& InAssetName)
	{
		return FindObject<AssetType>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), RebuildFolder, *InAssetName, *InAssetName));
	}

	// Takes an asset a script created in the test mount out of it again: it is no longer an asset, and goes away with the next garbage collection.
	inline void ReleaseRebuiltAsset(UObject* InAsset)
	{
		if (!InAsset)
		{
			return;
		}
		FAssetRegistryModule::AssetDeleted(InAsset);
		UPackage* Package = InAsset->GetPackage();
		InAsset->ClearFlags(RF_Public | RF_Standalone);
		InAsset->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		InAsset->SetFlags(RF_Transient);
		if (Package)
		{
			Package->SetDirtyFlag(false);
			Package->SetFlags(RF_Transient);
		}
	}

	// Adds every difference to the test's log, so a failed round trip says what differs.
	inline void ReportDifferences(FAutomationTestBase& Test, const TCHAR* InWhat, const TArray<FString>& InDifferences)
	{
		for (const FString& Difference : InDifferences)
		{
			Test.AddInfo(FString::Printf(TEXT("%s: %s"), InWhat, *Difference));
		}
	}

	inline bool AnyLineContains(const TArray<FString>& InLines, const FString& InText)
	{
		return InLines.ContainsByPredicate([&InText](const FString& Line) { return Line.Contains(InText); });
	}

	inline int32 IndexOfLineContaining(const TArray<FString>& InLines, const FString& InText)
	{
		return InLines.IndexOfByPredicate([&InText](const FString& Line) { return Line.Contains(InText); });
	}

	inline TArray<FString> CompareRebuilt(const UIKRigDefinition* InOriginal, const UIKRigDefinition* InRebuilt)
	{
		return UIKRigPythonEmitter::CompareIKRigs(InOriginal, InRebuilt);
	}

	inline TArray<FString> CompareRebuilt(const UIKRetargeter* InOriginal, const UIKRetargeter* InRebuilt)
	{
		return UIKRigPythonEmitter::CompareRetargeters(InOriginal, InRebuilt);
	}

	// Runs InLines, a script that makes the asset InAssetName in the rebuild folder, checks that it raised nothing, and puts the differences
	// between InOriginal and the asset it made in OutDifferences, then releases that asset. False if it compared nothing: Python is not
	// initialized (noted in the test log), or the script did not run or made no asset (test errors).
	template<typename AssetType>
	bool RunAndCompare(FAutomationTestBase& Test, const AssetType* InOriginal, const TArray<FString>& InLines, const FString& InAssetName, TArray<FString>& OutDifferences)
	{
		if (!IsPythonInitialized())
		{
			NotePythonNotInitialized(Test);
			return false;
		}
		const FScriptRun Run = RunPythonScript(InLines, InAssetName);
		if (!Test.TestTrue(TEXT("The generated script ran"), Run.bRan))
		{
			return false;
		}
		TestRaisedNothing(Test, TEXT("The generated script raises nothing"), Run.Raised);
		AssetType* Rebuilt = FindRebuiltAsset<AssetType>(InAssetName);
		if (!Test.TestNotNull(TEXT("The script created the asset in the given folder"), Rebuilt) || !Rebuilt)
		{
			return false;
		}
		OutDifferences = CompareRebuilt(InOriginal, Rebuilt);
		ReportDifferences(Test, TEXT("Difference"), OutDifferences);
		ReleaseRebuiltAsset(Rebuilt);
		return true;
	}

	// The objects of InClass in the rebuild folder (not the ones released from it).
	inline TArray<UObject*> FindRebuiltAssets(const UClass* InClass)
	{
		TArray<UObject*> Found;
		const FString Prefix = FString(RebuildFolder) + TEXT("/");
		ForEachObjectOfClass(InClass, [&Found, &Prefix](UObject* InObject)
		{
			if (InObject && InObject->GetPathName().StartsWith(Prefix))
			{
				Found.Add(InObject);
			}
		});
		return Found;
	}

	// An IK Rig with two goals with changed goal settings, two retarget chains, a Full Body IK solver with changed settings, goal settings and bone
	// settings, and a disabled limb solver with changed settings.
	struct FEmitterIKRig : FTestCharacter
	{
		bool bBuilt = false;

		FEmitterIKRig()
		{
			UIKRigController* Controller = RigController;
			if (!Controller)
			{
				return;
			}
			const bool bGoals = Controller->AddNewGoal(TEXT("FootGoal"), TEXT("Foot")) == FName(TEXT("FootGoal"))
				&& Controller->AddNewGoal(TEXT("HeadGoal"), TEXT("Head")) == FName(TEXT("HeadGoal"));
			UIKRigEffectorGoal* FootGoal = Controller->GetGoal(TEXT("FootGoal"));
			if (!bGoals || !FootGoal)
			{
				return;
			}
			FootGoal->PositionAlpha = 0.25f;
			FootGoal->bExposeRotation = true;
			FootGoal->PreviewMode = EIKRigGoalPreviewMode::Absolute;

			const bool bChains = Controller->AddRetargetChain(TEXT("Spine"), TEXT("Spine"), TEXT("Head"), TEXT("HeadGoal")) == FName(TEXT("Spine"))
				&& Controller->AddRetargetChain(TEXT("Leg"), TEXT("Thigh"), TEXT("Foot"), TEXT("FootGoal")) == FName(TEXT("Leg"));

			const int32 FBIKIndex = Controller->AddSolver(FIKRigFullBodyIKSolver::StaticStruct()->GetPathName());
			const int32 LimbIndex = Controller->AddSolver(FIKRigLimbSolver::StaticStruct()->GetPathName());
			UIKRigFBIKController* FBIK = Cast<UIKRigFBIKController>(Controller->GetSolverController(FBIKIndex));
			UIKRigLimbSolverController* Limb = Cast<UIKRigLimbSolverController>(Controller->GetSolverController(LimbIndex));
			if (!bChains || !FBIK || !Limb)
			{
				return;
			}

			Controller->SetStartBone(TEXT("Pelvis"), FBIKIndex);
			Controller->ConnectGoalToSolver(TEXT("FootGoal"), FBIKIndex);
			Controller->ConnectGoalToSolver(TEXT("HeadGoal"), FBIKIndex);
			FIKRigFBIKSettings FBIKSettings = FBIK->GetSolverSettings();
			FBIKSettings.Iterations = 7;
			FBIKSettings.bAllowStretch = true;
			FBIK->SetSolverSettings(FBIKSettings);
			FIKRigFBIKGoalSettings GoalSettings = FBIK->GetGoalSettings(TEXT("FootGoal"));
			GoalSettings.ChainDepth = 2;
			GoalSettings.StrengthAlpha = 0.5f;
			FBIK->SetGoalSettings(TEXT("FootGoal"), GoalSettings);
			const bool bBoneSetting = Controller->AddBoneSetting(TEXT("Spine"), FBIKIndex);
			FIKRigFBIKBoneSettings BoneSettings = FBIK->GetBoneSettings(TEXT("Spine"));
			BoneSettings.RotationStiffness = 0.75f;
			BoneSettings.X = EPBIKLimitType::Limited;
			BoneSettings.MinX = -10.0f;
			BoneSettings.MaxX = 20.0f;
			FBIK->SetBoneSettings(TEXT("Spine"), BoneSettings);

			Controller->SetStartBone(TEXT("Thigh"), LimbIndex);
			Controller->ConnectGoalToSolver(TEXT("FootGoal"), LimbIndex);
			FIKRigLimbSolverSettings LimbSettings = Limb->GetSolverSettings();
			LimbSettings.MaxIterations = 5;
			LimbSettings.bEnableTwistCorrection = true;
			Limb->SetSolverSettings(LimbSettings);
			Controller->SetSolverEnabled(LimbIndex, false);

			bBuilt = bBoneSetting && FBIKIndex == 0 && LimbIndex == 1;
		}
	};

	// A retargeter with the default op stack, a changed op setting, a non-default target retarget pose, a variable and an override set.
	struct FEmitterRetargeter : FAlignableRetargeter
	{
		bool bBuilt = false;
		FName FKChainsOpName;
		FName OverrideSetName;

		FEmitterRetargeter()
		{
			if (!Controller)
			{
				return;
			}

			// the default ops, with a changed setting on the FK Chains op
			UIKRetargetFKChainsController* FKChains = nullptr;
			for (int32 OpIndex = 0; OpIndex < Controller->GetNumRetargetOps() && !FKChains; ++OpIndex)
			{
				FKChains = Cast<UIKRetargetFKChainsController>(Controller->GetOpController(OpIndex));
				FKChainsOpName = FKChains ? Controller->GetOpName(OpIndex) : NAME_None;
			}
			if (!FKChains)
			{
				return;
			}
			FIKRetargetFKChainsOpSettings Settings = FKChains->GetSettings();
			Settings.MaxLOD = 3;
			FKChains->SetSettings(Settings);

			// a target retarget pose that is not the default pose, and is the current pose
			const FName PoseName = Controller->CreateRetargetPose(TEXT("Bent"), ERetargetSourceOrTarget::Target);
			Controller->SetRotationOffsetForRetargetPoseBone(TEXT("Spine"), FQuat(FVector::XAxisVector, 0.5), ERetargetSourceOrTarget::Target);
			Controller->SetRootOffsetInRetargetPose(FVector(0.0, 0.0, 5.0), ERetargetSourceOrTarget::Target);

			// a variable
			const FName Variable = Controller->AddNewVariable(TEXT("Speed"));
			const bool bVariable = Controller->SetVariableValueType(Variable, EPropertyBagPropertyType::Float)
				&& Controller->SetVariableDefaultValue(Variable, TEXT("2.5"));

			// an override set that overrides the FK Chains op's IK Rig with the source IK Rig
			OverrideSetName = Controller->AddNewRetargetOverrideSet(TEXT("Overrides"));
			const UIKRigDefinition* SourceRig = Source.IKRig.Get();
			const bool bOverride = SourceRig
				&& Controller->AddPropertyOverrideToOp(OverrideSetName, FKChainsOpName, TEXT("IKRigAsset"))
				&& Controller->SetPropertyOverrideValue(OverrideSetName, FKChainsOpName, TEXT("IKRigAsset"), SourceRig->GetPathName())
				&& Controller->SetOverrideSetActiveByDefault(OverrideSetName, true);

			bBuilt = PoseName == FName(TEXT("Bent")) && bVariable && bOverride;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterIKRigRoundTripTest, "Animation.IKRig.Scripting.PythonEmitter.IKRigRoundTrips", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterIKRigRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;
	FEmitterIKRig Original;
	const UIKRigDefinition* OriginalRig = Original.IKRig.Get();
	if (!TestTrue(TEXT("The IK Rig is built"), Original.bBuilt) || !TestNotNull(TEXT("IK Rig"), OriginalRig) || !OriginalRig)
	{
		return false;
	}

	const FString AssetName = MakeAssetName(TEXT("IK_RoundTrip"));
	FString Raised;
	TArray<FString> Lines;
	Raised = CaptureScriptErrors([&]() { Lines = UIKRigPythonEmitter::GenerateIKRigPythonCommands(OriginalRig, RebuildFolder, AssetName); });
	TestRaisedNothing(*this, TEXT("Generating the IK Rig script raises nothing"), Raised);
	TestTrue(TEXT("The script creates the IK Rig through the factory"), AnyLineContains(Lines, TEXT("create_new_ik_rig_asset(")));
	TestTrue(TEXT("The script sets the solver settings through the solver controller"), AnyLineContains(Lines, TEXT("solver_controller.set_solver_settings")));
	TestTrue(TEXT("The script sets the bone settings through the solver controller"), AnyLineContains(Lines, TEXT("solver_controller.set_bone_settings")));
	TestTrue(TEXT("The script sets the goal settings through the solver controller"), AnyLineContains(Lines, TEXT("solver_controller.set_goal_settings")));
	TestTrue(TEXT("The script adds the retarget chains"), AnyLineContains(Lines, TEXT("add_retarget_chain('Leg'")));

	TArray<FString> Unsettable;
	Raised = CaptureScriptErrors([&]() { Unsettable = UIKRigPythonEmitter::GetIKRigUnsettableFields(OriginalRig); });
	TestRaisedNothing(*this, TEXT("Listing the unsettable fields raises nothing"), Raised);
	TestTrue(TEXT("Everything in this IK Rig can be set through the script API"), Unsettable.IsEmpty());
	ReportDifferences(*this, TEXT("Unsettable"), Unsettable);

	if (!IsPythonInitialized())
	{
		NotePythonNotInitialized(*this);
		return true;
	}

	const FScriptRun Run = RunPythonScript(Lines, AssetName);
	TestTrue(TEXT("The generated script ran"), Run.bRan);
	TestRaisedNothing(*this, TEXT("The generated script raises nothing"), Run.Raised);
	UIKRigDefinition* RebuiltRig = FindRebuiltAsset<UIKRigDefinition>(AssetName);
	if (!TestNotNull(TEXT("The script created the IK Rig in the given folder"), RebuiltRig) || !RebuiltRig)
	{
		return false;
	}

	TArray<FString> Differences;
	Raised = CaptureScriptErrors([&]() { Differences = UIKRigPythonEmitter::CompareIKRigs(OriginalRig, RebuiltRig); });
	TestRaisedNothing(*this, TEXT("Comparing the IK Rigs raises nothing"), Raised);
	TestTrue(TEXT("The rebuilt IK Rig is equal to the original"), Differences.IsEmpty());
	ReportDifferences(*this, TEXT("Difference"), Differences);

	// the comparison sees a change in the rebuilt IK Rig, by its path
	const UIKRigController* RebuiltController = UIKRigController::GetController(RebuiltRig);
	if (UIKRigEffectorGoal* RebuiltGoal = RebuiltController ? RebuiltController->GetGoal(TEXT("FootGoal")) : nullptr)
	{
		RebuiltGoal->PositionAlpha = 0.75f;
		Differences = UIKRigPythonEmitter::CompareIKRigs(OriginalRig, RebuiltRig);
		TestTrue(TEXT("A changed goal setting is a difference named by its path"), AnyLineContains(Differences, TEXT("Goals[0].PositionAlpha")));
	}
	else
	{
		AddError(TEXT("The rebuilt IK Rig has the goal FootGoal"));
	}

	ReleaseRebuiltAsset(RebuiltRig);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterRetargeterRoundTripTest, "Animation.IKRig.Scripting.PythonEmitter.RetargeterRoundTrips", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterRetargeterRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;
	FEmitterRetargeter Original;
	const UIKRetargeter* OriginalRetargeter = Original.Retargeter.Get();
	if (!TestTrue(TEXT("The retargeter is built"), Original.bBuilt) || !TestNotNull(TEXT("Retargeter"), OriginalRetargeter) || !OriginalRetargeter)
	{
		return false;
	}

	const FString AssetName = MakeAssetName(TEXT("RTG_RoundTrip"));
	FString Raised;
	TArray<FString> Lines;
	Raised = CaptureScriptErrors([&]() { Lines = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(OriginalRetargeter, RebuildFolder, AssetName); });
	TestRaisedNothing(*this, TEXT("Generating the retargeter script raises nothing"), Raised);
	TestTrue(TEXT("The script adds the ops"), AnyLineContains(Lines, TEXT("add_retarget_op(")));
	TestTrue(TEXT("The script sets the op settings through the op controller"), AnyLineContains(Lines, TEXT("op_controller.set_settings")));
	TestTrue(TEXT("The script sets the retarget pose bone offsets"), AnyLineContains(Lines, TEXT("set_rotation_offset_for_retarget_pose_bone('Spine'")));
	TestTrue(TEXT("The script adds the override set"), AnyLineContains(Lines, TEXT("add_new_retarget_override_set('Overrides')")));

	TArray<FString> Unsettable;
	Raised = CaptureScriptErrors([&]() { Unsettable = UIKRigPythonEmitter::GetRetargeterUnsettableFields(OriginalRetargeter); });
	TestRaisedNothing(*this, TEXT("Listing the unsettable fields raises nothing"), Raised);
	TestTrue(TEXT("Everything in this retargeter can be set through the script API"), Unsettable.IsEmpty());
	ReportDifferences(*this, TEXT("Unsettable"), Unsettable);

	if (!IsPythonInitialized())
	{
		NotePythonNotInitialized(*this);
		return true;
	}

	const FScriptRun Run = RunPythonScript(Lines, AssetName);
	TestTrue(TEXT("The generated script ran"), Run.bRan);
	TestRaisedNothing(*this, TEXT("The generated script raises nothing"), Run.Raised);
	UIKRetargeter* RebuiltRetargeter = FindRebuiltAsset<UIKRetargeter>(AssetName);
	if (!TestNotNull(TEXT("The script created the retargeter in the given folder"), RebuiltRetargeter) || !RebuiltRetargeter)
	{
		return false;
	}

	TArray<FString> Differences;
	Raised = CaptureScriptErrors([&]() { Differences = UIKRigPythonEmitter::CompareRetargeters(OriginalRetargeter, RebuiltRetargeter); });
	TestRaisedNothing(*this, TEXT("Comparing the retargeters raises nothing"), Raised);
	TestTrue(TEXT("The rebuilt retargeter is equal to the original"), Differences.IsEmpty());
	ReportDifferences(*this, TEXT("Difference"), Differences);

	// the comparison sees a change in the rebuilt retargeter, by its path
	if (UIKRetargeterController* RebuiltController = UIKRetargeterController::GetController(RebuiltRetargeter))
	{
		RebuiltController->SetRootOffsetInRetargetPose(FVector(0.0, 0.0, 9.0), ERetargetSourceOrTarget::Target);
		Differences = UIKRigPythonEmitter::CompareRetargeters(OriginalRetargeter, RebuiltRetargeter);
		TestTrue(TEXT("A changed retarget pose is a difference named by its path"), AnyLineContains(Differences, TEXT("TargetRetargetPoses['Bent'].RootTranslationOffset")));
	}

	ReleaseRebuiltAsset(RebuiltRetargeter);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterUnsettableTest, "Animation.IKRig.Scripting.PythonEmitter.ReportsWhatTheAPICannotSet", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterUnsettableTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;

	// an IK Rig whose bone size, which is not editable and has no controller function, is not the default
	FTestCharacter Character;
	UIKRigDefinition* Rig = Character.IKRig.Get();
	const FFloatProperty* BoneSizeProperty = CastField<FFloatProperty>(UIKRigDefinition::StaticClass()->FindPropertyByName(TEXT("BoneSize")));
	if (!TestNotNull(TEXT("IK Rig"), Rig) || !Rig || !TestNotNull(TEXT("The IK Rig's BoneSize property"), BoneSizeProperty) || !BoneSizeProperty)
	{
		return false;
	}
	TestTrue(TEXT("Nothing in a new IK Rig is unsettable"), UIKRigPythonEmitter::GetIKRigUnsettableFields(Rig).IsEmpty());
	BoneSizeProperty->SetPropertyValue_InContainer(Rig, 5.0f);

	TArray<FString> RigUnsettable;
	FString Raised = CaptureScriptErrors([&]() { RigUnsettable = UIKRigPythonEmitter::GetIKRigUnsettableFields(Rig); });
	TestRaisedNothing(*this, TEXT("Listing the unsettable fields of the IK Rig raises nothing"), Raised);
	TestEqual(TEXT("One field of the IK Rig is unsettable"), RigUnsettable.Num(), 1);
	TestTrue(TEXT("The unsettable field of the IK Rig is its bone size"), AnyLineContains(RigUnsettable, TEXT("BoneSize: ")));
	const TArray<FString> RigLines = UIKRigPythonEmitter::GenerateIKRigPythonCommands(Rig, RebuildFolder, TEXT("IK_Unsettable"));
	TestTrue(TEXT("The IK Rig script names the bone size in a comment"), AnyLineContains(RigLines, TEXT("# Not settable through the script API: BoneSize: ")));

	// a retargeter with a retarget profile stored on the asset, which no controller function adds
	FTestRetargeter Fixture;
	UIKRetargeter* Retargeter = Fixture.Retargeter.Get();
	const FMapProperty* ProfilesProperty = CastField<FMapProperty>(UIKRetargeter::StaticClass()->FindPropertyByName(TEXT("Profiles")));
	if (!TestNotNull(TEXT("Retargeter"), Retargeter) || !Retargeter || !TestNotNull(TEXT("The retargeter's Profiles property"), ProfilesProperty) || !ProfilesProperty)
	{
		return false;
	}
	TestTrue(TEXT("Nothing in a new retargeter is unsettable"), UIKRigPythonEmitter::GetRetargeterUnsettableFields(Retargeter).IsEmpty());
	TMap<FName, FRetargetProfile>* Profiles = ProfilesProperty->ContainerPtrToValuePtr<TMap<FName, FRetargetProfile>>(Retargeter);
	if (!TestNotNull(TEXT("The retargeter's profiles"), Profiles) || !Profiles)
	{
		return false;
	}
	Profiles->Add(TEXT("StoredProfile")).bForceAllIKOff = true;

	TArray<FString> RetargeterUnsettable;
	Raised = CaptureScriptErrors([&]() { RetargeterUnsettable = UIKRigPythonEmitter::GetRetargeterUnsettableFields(Retargeter); });
	TestRaisedNothing(*this, TEXT("Listing the unsettable fields of the retargeter raises nothing"), Raised);
	TestEqual(TEXT("One field of the retargeter is unsettable"), RetargeterUnsettable.Num(), 1);
	TestTrue(TEXT("The unsettable field of the retargeter is its stored profile"), AnyLineContains(RetargeterUnsettable, TEXT("Profiles['StoredProfile']: ")));
	const TArray<FString> RetargeterLines = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(Retargeter, RebuildFolder, TEXT("RTG_Unsettable"));
	TestTrue(TEXT("The retargeter script names the stored profile in a comment"), AnyLineContains(RetargeterLines, TEXT("# Not settable through the script API: Profiles['StoredProfile']: ")));

	// the round trip of the IK Rig reports the unsettable field as its only difference
	const FString AssetName = MakeAssetName(TEXT("IK_Unsettable"));
	TArray<FString> Differences;
	if (RunAndCompare(*this, Rig, UIKRigPythonEmitter::GenerateIKRigPythonCommands(Rig, RebuildFolder, AssetName), AssetName, Differences))
	{
		TestEqual(TEXT("The rebuilt IK Rig has one difference"), Differences.Num(), 1);
		TestTrue(TEXT("The difference is the unsettable bone size"), AnyLineContains(Differences, TEXT("BoneSize: ")));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterRefusalTest, "Animation.IKRig.Scripting.PythonEmitter.RefusesInvalidArguments", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterRefusalTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;
	FEmitterIKRig RigFixture;
	FEmitterRetargeter RetargeterFixture;
	const UIKRigDefinition* Rig = RigFixture.IKRig.Get();
	const UIKRetargeter* Retargeter = RetargeterFixture.Retargeter.Get();
	if (!TestNotNull(TEXT("IK Rig"), Rig) || !Rig || !TestNotNull(TEXT("Retargeter"), Retargeter) || !Retargeter)
	{
		return false;
	}

	// copies to check that a refused call changes nothing
	const UIKRigDefinition* RigBefore = DuplicateObject<UIKRigDefinition>(Rig, GetTransientPackage());
	const UIKRetargeter* RetargeterBefore = DuplicateObject<UIKRetargeter>(Retargeter, GetTransientPackage());
	if (!TestNotNull(TEXT("Copy of the IK Rig"), RigBefore) || !RigBefore || !TestNotNull(TEXT("Copy of the retargeter"), RetargeterBefore) || !RetargeterBefore)
	{
		return false;
	}
	TestTrue(TEXT("The copy of the IK Rig is equal to it"), UIKRigPythonEmitter::CompareIKRigs(Rig, RigBefore).IsEmpty());
	TestTrue(TEXT("The copy of the retargeter is equal to it"), UIKRigPythonEmitter::CompareRetargeters(Retargeter, RetargeterBefore).IsEmpty());

	// no asset
	TArray<FString> Result = { TEXT("not cleared") };
	FString Raised = CaptureScriptErrors([&]() { Result = UIKRigPythonEmitter::GenerateIKRigPythonCommands(nullptr, RebuildFolder, TEXT("IK_None")); });
	TestTrue(TEXT("Generating a script for no IK Rig raises a script error naming the function"), Raised.Contains(TEXT("GenerateIKRigPythonCommands: ")));
	TestTrue(TEXT("Generating a script for no IK Rig returns no lines"), Result.IsEmpty());

	Result = { TEXT("not cleared") };
	Raised = CaptureScriptErrors([&]() { Result = UIKRigPythonEmitter::GetIKRigUnsettableFields(nullptr); });
	TestTrue(TEXT("Listing the unsettable fields of no IK Rig raises a script error naming the function"), Raised.Contains(TEXT("GetIKRigUnsettableFields: ")));
	TestTrue(TEXT("Listing the unsettable fields of no IK Rig returns nothing"), Result.IsEmpty());

	Result = { TEXT("not cleared") };
	Raised = CaptureScriptErrors([&]() { Result = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(nullptr, RebuildFolder, TEXT("RTG_None")); });
	TestTrue(TEXT("Generating a script for no retargeter raises a script error naming the function"), Raised.Contains(TEXT("GenerateRetargeterPythonCommands: ")));
	TestTrue(TEXT("Generating a script for no retargeter returns no lines"), Result.IsEmpty());

	Result = { TEXT("not cleared") };
	Raised = CaptureScriptErrors([&]() { Result = UIKRigPythonEmitter::GetRetargeterUnsettableFields(nullptr); });
	TestTrue(TEXT("Listing the unsettable fields of no retargeter raises a script error naming the function"), Raised.Contains(TEXT("GetRetargeterUnsettableFields: ")));
	TestTrue(TEXT("Listing the unsettable fields of no retargeter returns nothing"), Result.IsEmpty());

	for (const bool bFirst : { true, false })
	{
		Result = { TEXT("not cleared") };
		Raised = CaptureScriptErrors([&]() { Result = UIKRigPythonEmitter::CompareIKRigs(bFirst ? nullptr : Rig, bFirst ? Rig : nullptr); });
		TestTrue(TEXT("Comparing an IK Rig with none raises a script error naming the function"), Raised.Contains(TEXT("CompareIKRigs: ")));
		TestTrue(TEXT("Comparing an IK Rig with none returns nothing"), Result.IsEmpty());

		Result = { TEXT("not cleared") };
		Raised = CaptureScriptErrors([&]() { Result = UIKRigPythonEmitter::CompareRetargeters(bFirst ? nullptr : Retargeter, bFirst ? Retargeter : nullptr); });
		TestTrue(TEXT("Comparing a retargeter with none raises a script error naming the function"), Raised.Contains(TEXT("CompareRetargeters: ")));
		TestTrue(TEXT("Comparing a retargeter with none returns nothing"), Result.IsEmpty());
	}

	// a folder or name that does not make a valid package in a mounted content folder
	const TPair<const TCHAR*, const TCHAR*> BadDestinations[] =
	{
		{ TEXT(""), TEXT("IK_Name") },
		{ TEXT("NotALongPackagePath"), TEXT("IK_Name") },
		{ TEXT("/NotAMountedRoot/Folder"), TEXT("IK_Name") },
		{ RebuildFolder, TEXT("") },
		{ RebuildFolder, TEXT("Bad.Name") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Destination : BadDestinations)
	{
		const FString What = FString::Printf(TEXT("folder '%s' and name '%s'"), Destination.Key, Destination.Value);
		Result = { TEXT("not cleared") };
		Raised = CaptureScriptErrors([&]() { Result = UIKRigPythonEmitter::GenerateIKRigPythonCommands(Rig, Destination.Key, Destination.Value); });
		TestTrue(*FString::Printf(TEXT("Generating an IK Rig script for %s raises a script error naming the function"), *What), Raised.Contains(TEXT("GenerateIKRigPythonCommands: ")));
		TestTrue(*FString::Printf(TEXT("Generating an IK Rig script for %s returns no lines"), *What), Result.IsEmpty());

		Result = { TEXT("not cleared") };
		Raised = CaptureScriptErrors([&]() { Result = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(Retargeter, Destination.Key, Destination.Value); });
		TestTrue(*FString::Printf(TEXT("Generating a retargeter script for %s raises a script error naming the function"), *What), Raised.Contains(TEXT("GenerateRetargeterPythonCommands: ")));
		TestTrue(*FString::Printf(TEXT("Generating a retargeter script for %s returns no lines"), *What), Result.IsEmpty());
	}

	// the refused calls, and the ones that succeeded, changed nothing
	TestTrue(TEXT("The IK Rig is unchanged"), UIKRigPythonEmitter::CompareIKRigs(Rig, RigBefore).IsEmpty());
	TestTrue(TEXT("The retargeter is unchanged"), UIKRigPythonEmitter::CompareRetargeters(Retargeter, RetargeterBefore).IsEmpty());

	// the comparisons are not blind: a change in the copy is a difference
	UIKRigController* CopyController = UIKRigController::GetController(RigBefore);
	if (TestNotNull(TEXT("Controller of the copy of the IK Rig"), CopyController) && CopyController)
	{
		CopyController->SetRetargetRoot(TEXT("Spine"));
		TestTrue(TEXT("A changed retarget root is a difference named by its path"),
			AnyLineContains(UIKRigPythonEmitter::CompareIKRigs(Rig, RigBefore), TEXT("RetargetDefinition.")));
	}

	return true;
}

namespace UE::IKRigEditor::Tests::PythonEmitter
{
	// The controller of the first op in the stack whose controller is a ControllerType, and that op's index (INDEX_NONE if there is none).
	template<typename ControllerType>
	ControllerType* FindOpController(UIKRetargeterController& InController, int32& OutOpIndex)
	{
		for (OutOpIndex = 0; OutOpIndex < InController.GetNumRetargetOps(); ++OutOpIndex)
		{
			if (ControllerType* OpController = Cast<ControllerType>(InController.GetOpController(OutOpIndex)))
			{
				return OpController;
			}
		}
		OutOpIndex = INDEX_NONE;
		return nullptr;
	}

	// Generates the script that rebuilds InRetargeter, and checks that the round trip rebuilds it with no difference.
	inline void TestRetargeterRoundTrip(FAutomationTestBase& Test, const UIKRetargeter* InRetargeter, const TArray<FString>& InLines, const FString& InAssetName)
	{
		TArray<FString> Differences;
		if (RunAndCompare(Test, InRetargeter, InLines, InAssetName, Differences))
		{
			Test.TestTrue(TEXT("The rebuilt retargeter is equal to the original"), Differences.IsEmpty());
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterEscapesNamesTest, "Animation.IKRig.Scripting.PythonEmitter.EscapesNamesInScripts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterEscapesNamesTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;

	// an IK Rig whose goal and chain names hold a quote and a backslash, with the goal in a Full Body IK solver, which has goal settings for it
	FTestCharacter Character;
	UIKRigController* RigController = Character.RigController;
	const UIKRigDefinition* Rig = Character.IKRig.Get();
	if (!TestNotNull(TEXT("IK Rig controller"), RigController) || !RigController || !TestNotNull(TEXT("IK Rig"), Rig) || !Rig)
	{
		return false;
	}
	const FName GoalName(TEXT("Foot'Goal\\Q"));
	const FName ChainName(TEXT("Leg'Chain\\Q"));
	TestEqual(TEXT("The goal keeps its name"), RigController->AddNewGoal(GoalName, TEXT("Foot")), GoalName);
	TestEqual(TEXT("The chain keeps its name"), RigController->AddRetargetChain(ChainName, TEXT("Thigh"), TEXT("Foot"), GoalName), ChainName);
	const int32 SolverIndex = RigController->AddSolver(FIKRigFullBodyIKSolver::StaticStruct()->GetPathName());
	TestTrue(TEXT("The goal is connected to the solver"), RigController->ConnectGoalToSolver(GoalName, SolverIndex));

	const FString RigAssetName = MakeAssetName(TEXT("IK_Escapes"));
	const TArray<FString> RigLines = UIKRigPythonEmitter::GenerateIKRigPythonCommands(Rig, RebuildFolder, RigAssetName);
	TestFalse(TEXT("No line of the IK Rig script holds the goal name unescaped"), AnyLineContains(RigLines, TEXT("Foot'Goal")));
	TestFalse(TEXT("No line of the IK Rig script holds the chain name unescaped"), AnyLineContains(RigLines, TEXT("Leg'Chain")));
	TestTrue(TEXT("The IK Rig script holds the goal name escaped"), AnyLineContains(RigLines, TEXT("'Foot\\'Goal\\\\Q'")));
	TArray<FString> Differences;
	if (RunAndCompare(*this, Rig, RigLines, RigAssetName, Differences))
	{
		TestTrue(TEXT("The rebuilt IK Rig is equal to the original"), Differences.IsEmpty());
	}

	// a retargeter with an op whose name holds a quote and a backslash
	FAlignableRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	const UIKRetargeter* Retargeter = Fixture.Retargeter.Get();
	if (!TestNotNull(TEXT("Retargeter controller"), Controller) || !Controller || !TestNotNull(TEXT("Retargeter"), Retargeter) || !Retargeter)
	{
		return false;
	}
	const FName OpName(TEXT("FK'Chains\\Q"));
	TestEqual(TEXT("The op keeps its name"), Controller->SetOpName(OpName, 1), OpName);
	const FString AssetName = MakeAssetName(TEXT("RTG_Escapes"));
	const TArray<FString> Lines = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(Retargeter, RebuildFolder, AssetName);
	TestFalse(TEXT("No line of the retargeter script holds the op name unescaped"), AnyLineContains(Lines, TEXT("FK'Chains")));
	TestRetargeterRoundTrip(*this, Retargeter, Lines, AssetName);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterQuotesNestedNamesTest, "Animation.IKRig.Scripting.PythonEmitter.QuotesNamesInSettingsText", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterQuotesNestedNamesTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;

	// an IK Rig whose goal, named with a space, has goal settings in a Full Body IK solver (the settings name their goal)
	FTestCharacter Character;
	UIKRigController* RigController = Character.RigController;
	const UIKRigDefinition* Rig = Character.IKRig.Get();
	if (!TestNotNull(TEXT("IK Rig controller"), RigController) || !RigController || !TestNotNull(TEXT("IK Rig"), Rig) || !Rig)
	{
		return false;
	}
	const FName GoalName(TEXT("Foot Goal"));
	TestEqual(TEXT("The goal keeps its name"), RigController->AddNewGoal(GoalName, TEXT("Foot")), GoalName);
	const int32 SolverIndex = RigController->AddSolver(FIKRigFullBodyIKSolver::StaticStruct()->GetPathName());
	TestTrue(TEXT("The goal is connected to the solver"), RigController->ConnectGoalToSolver(GoalName, SolverIndex));

	const FString RigAssetName = MakeAssetName(TEXT("IK_Spaces"));
	const TArray<FString> RigLines = UIKRigPythonEmitter::GenerateIKRigPythonCommands(Rig, RebuildFolder, RigAssetName);
	TestFalse(TEXT("The settings text does not hold the goal name unquoted"), AnyLineContains(RigLines, TEXT("=Foot Goal")));
	TArray<FString> Differences;
	if (RunAndCompare(*this, Rig, RigLines, RigAssetName, Differences))
	{
		TestTrue(TEXT("The rebuilt IK Rig is equal to the original"), Differences.IsEmpty());
	}

	// a retargeter whose chains, named with a space, are in the FK Chains op's per-chain settings
	FTestRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	const UIKRetargeter* Retargeter = Fixture.Retargeter.Get();
	if (!TestNotNull(TEXT("Retargeter controller"), Controller) || !Controller || !TestNotNull(TEXT("Retargeter"), Retargeter) || !Retargeter)
	{
		return false;
	}
	for (FTestCharacter* FixtureCharacter : { &Fixture.Source, &Fixture.Target })
	{
		if (FixtureCharacter->RigController)
		{
			FixtureCharacter->RigController->AddRetargetChain(TEXT("Left Leg"), TEXT("Thigh"), TEXT("Foot"), NAME_None);
		}
	}
	Controller->AddDefaultOps();
	const FString AssetName = MakeAssetName(TEXT("RTG_Spaces"));
	const TArray<FString> Lines = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(Retargeter, RebuildFolder, AssetName);
	TestFalse(TEXT("The settings text does not hold the chain name unquoted"), AnyLineContains(Lines, TEXT("=Left Leg")));
	TestRetargeterRoundTrip(*this, Retargeter, Lines, AssetName);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterNearZeroTest, "Animation.IKRig.Scripting.PythonEmitter.ComparesValuesNearZero", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterNearZeroTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FEmitterIKRig Fixture;
	UIKRigController* Controller = Fixture.RigController;
	UIKRigEffectorGoal* Goal = Controller ? Controller->GetGoal(TEXT("FootGoal")) : nullptr;
	const UIKRigDefinition* Rig = Fixture.IKRig.Get();
	if (!TestNotNull(TEXT("The IK Rig's goal"), Goal) || !Goal || !TestNotNull(TEXT("IK Rig"), Rig) || !Rig)
	{
		return false;
	}
	Goal->RotationAlpha = 0.0f;
	const UIKRigDefinition* Copy = DuplicateObject<UIKRigDefinition>(Rig, GetTransientPackage());
	const UIKRigController* CopyController = UIKRigController::GetController(Copy);
	UIKRigEffectorGoal* CopyGoal = CopyController ? CopyController->GetGoal(TEXT("FootGoal")) : nullptr;
	if (!TestNotNull(TEXT("The copy's goal"), CopyGoal) || !CopyGoal)
	{
		return false;
	}
	TestTrue(TEXT("The copy is equal to the IK Rig"), UIKRigPythonEmitter::CompareIKRigs(Rig, Copy).IsEmpty());

	// near zero, a difference is a difference unless it is below the absolute tolerance
	CopyGoal->RotationAlpha = 1.e-6f;
	TestTrue(TEXT("0.000001 against 0 is a difference"), AnyLineContains(UIKRigPythonEmitter::CompareIKRigs(Rig, Copy), TEXT("Goals[0].RotationAlpha")));
	CopyGoal->RotationAlpha = -1.e-6f;
	TestTrue(TEXT("-0.000001 against 0 is a difference"), AnyLineContains(UIKRigPythonEmitter::CompareIKRigs(Rig, Copy), TEXT("Goals[0].RotationAlpha")));
	CopyGoal->RotationAlpha = 1.e-12f;
	TestFalse(TEXT("1e-12 against 0 is within the absolute tolerance"), AnyLineContains(UIKRigPythonEmitter::CompareIKRigs(Rig, Copy), TEXT("Goals[0].RotationAlpha")));

	// away from zero, the tolerance is relative
	Goal->RotationAlpha = 0.5f;
	CopyGoal->RotationAlpha = 0.5000003f;
	TestFalse(TEXT("A difference in the last digits of a float is within the relative tolerance"), AnyLineContains(UIKRigPythonEmitter::CompareIKRigs(Rig, Copy), TEXT("Goals[0].RotationAlpha")));
	CopyGoal->RotationAlpha = 0.501f;
	TestTrue(TEXT("0.501 against 0.5 is a difference"), AnyLineContains(UIKRigPythonEmitter::CompareIKRigs(Rig, Copy), TEXT("Goals[0].RotationAlpha")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterTakenDestinationTest, "Animation.IKRig.Scripting.PythonEmitter.RefusesTakenDestinationBeforeCreating", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterTakenDestinationTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;
	FEmitterIKRig RigFixture;
	FEmitterRetargeter RetargeterFixture;
	const UIKRigDefinition* Rig = RigFixture.IKRig.Get();
	const UIKRetargeter* Retargeter = RetargeterFixture.Retargeter.Get();
	if (!TestNotNull(TEXT("IK Rig"), Rig) || !Rig || !TestNotNull(TEXT("Retargeter"), Retargeter) || !Retargeter)
	{
		return false;
	}

	const FString RigAssetName = MakeAssetName(TEXT("IK_Taken"));
	const FString AssetName = MakeAssetName(TEXT("RTG_Taken"));
	const TArray<FString> RigLines = UIKRigPythonEmitter::GenerateIKRigPythonCommands(Rig, RebuildFolder, RigAssetName);
	const TArray<FString> Lines = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(Retargeter, RebuildFolder, AssetName);

	// the scripts refuse a taken destination before they create anything
	const int32 RigCheck = IndexOfLineContaining(RigLines, TEXT("an asset of that name already"));
	TestTrue(TEXT("The IK Rig script checks its destination before it creates the IK Rig"), RigCheck != INDEX_NONE && RigCheck < IndexOfLineContaining(RigLines, TEXT("create_new_ik_rig_asset(")));
	const int32 Check = IndexOfLineContaining(Lines, TEXT("an asset of that name already"));
	TestTrue(TEXT("The retargeter script checks its destination before it creates the retargeter"), Check != INDEX_NONE && Check < IndexOfLineContaining(Lines, TEXT("create_asset(")));

	if (!IsPythonInitialized())
	{
		NotePythonNotInitialized(*this);
		return true;
	}

	// run each script twice: the second run raises and creates nothing
	struct FScriptToRun
	{
		const TArray<FString>& Lines;
		const FString& AssetName;
		const UClass* AssetClass;
	};
	const FScriptToRun Scripts[] = { { RigLines, RigAssetName, UIKRigDefinition::StaticClass() }, { Lines, AssetName, UIKRetargeter::StaticClass() } };
	for (const FScriptToRun& Script : Scripts)
	{
		const FScriptRun FirstRun = RunPythonScript(Script.Lines, Script.AssetName);
		TestTrue(TEXT("The script ran"), FirstRun.bRan);
		TestRaisedNothing(*this, TEXT("The first run of the script raises nothing"), FirstRun.Raised);
		const TArray<UObject*> MadeByFirstRun = FindRebuiltAssets(Script.AssetClass);
		const FScriptRun SecondRun = RunPythonScript(Script.Lines, Script.AssetName + TEXT("_Again"));
		TestTrue(TEXT("The second run of the script raises, naming the taken destination"), SecondRun.bRan && SecondRun.Raised.Contains(TEXT("an asset of that name already")));
		const TArray<UObject*> Made = FindRebuiltAssets(Script.AssetClass);
		TestEqual(TEXT("The second run of the script creates no asset"), Made.Num(), MadeByFirstRun.Num());
		for (UObject* Asset : Made)
		{
			ReleaseRebuiltAsset(Asset);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterPelvisBonesTest, "Animation.IKRig.Scripting.PythonEmitter.RestoresPelvisBones", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterPelvisBonesTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;
	FAlignableRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	const UIKRetargeter* Retargeter = Fixture.Retargeter.Get();
	if (!TestNotNull(TEXT("Retargeter controller"), Controller) || !Controller || !TestNotNull(TEXT("Retargeter"), Retargeter) || !Retargeter)
	{
		return false;
	}
	int32 PelvisIndex = INDEX_NONE;
	UIKRetargetPelvisMotionController* Pelvis = FindOpController<UIKRetargetPelvisMotionController>(*Controller, PelvisIndex);
	if (!TestNotNull(TEXT("Pelvis Motion op controller"), Pelvis) || !Pelvis)
	{
		return false;
	}
	Pelvis->SetSourcePelvisBone(TEXT("Spine"));
	Pelvis->SetTargetPelvisBone(TEXT("Thigh"));

	const FString AssetName = MakeAssetName(TEXT("RTG_Pelvis"));
	const TArray<FString> Lines = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(Retargeter, RebuildFolder, AssetName);
	TestTrue(TEXT("The script sets the source pelvis bone through its controller function"), AnyLineContains(Lines, TEXT("op_controller.set_source_pelvis_bone, 'Spine')")));
	TestTrue(TEXT("The script sets the target pelvis bone through its controller function"), AnyLineContains(Lines, TEXT("op_controller.set_target_pelvis_bone, 'Thigh')")));
	TestRetargeterRoundTrip(*this, Retargeter, Lines, AssetName);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterWeaponBonesTest, "Animation.IKRig.Scripting.PythonEmitter.RestoresWeaponBones", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterWeaponBonesTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;
	FAlignableRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	const UIKRetargeter* Retargeter = Fixture.Retargeter.Get();
	if (!TestNotNull(TEXT("Retargeter controller"), Controller) || !Controller || !TestNotNull(TEXT("Retargeter"), Retargeter) || !Retargeter)
	{
		return false;
	}
	int32 RunIKRigIndex = INDEX_NONE;
	FindOpController<UIKRetargetRunIKRigController>(*Controller, RunIKRigIndex);
	if (!TestTrue(TEXT("The retargeter has a Run IK Rig op"), RunIKRigIndex != INDEX_NONE))
	{
		return false;
	}
	const int32 WeaponIndex = Controller->AddRetargetOp(FIKRetargetWeaponGoalOp::StaticStruct(), Controller->GetOpName(RunIKRigIndex));
	UIKRetargetWeaponGoalsOpController* Weapon = Cast<UIKRetargetWeaponGoalsOpController>(Controller->GetOpController(WeaponIndex));
	if (!TestNotNull(TEXT("Weapon Goals op controller"), Weapon) || !Weapon)
	{
		return false;
	}
	Weapon->SetBone(ERetargetWeaponBone::LeftWeapon, TEXT("Head"));
	Weapon->SetBone(ERetargetWeaponBone::HandGun, TEXT("Spine"));

	const FString AssetName = MakeAssetName(TEXT("RTG_Weapon"));
	const TArray<FString> Lines = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(Retargeter, RebuildFolder, AssetName);
	TestTrue(TEXT("The script sets the left weapon bone through SetBone"), AnyLineContains(Lines, TEXT("op_controller.set_bone, unreal.RetargetWeaponBone.cast(0), 'Head')")));
	TestTrue(TEXT("The script sets the hand gun bone through SetBone"), AnyLineContains(Lines, TEXT("op_controller.set_bone, unreal.RetargetWeaponBone.cast(8), 'Spine')")));
	TestRetargeterRoundTrip(*this, Retargeter, Lines, AssetName);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterBonesToFilterTest, "Animation.IKRig.Scripting.PythonEmitter.RestoresBonesToFilter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterBonesToFilterTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;
	FAlignableRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	const UIKRetargeter* Retargeter = Fixture.Retargeter.Get();
	if (!TestNotNull(TEXT("Retargeter controller"), Controller) || !Controller || !TestNotNull(TEXT("Retargeter"), Retargeter) || !Retargeter)
	{
		return false;
	}
	const int32 FilterIndex = Controller->AddRetargetOp(FIKRetargetFilterBoneOp::StaticStruct());
	UIKRetargetFilterBoneController* Filter = Cast<UIKRetargetFilterBoneController>(Controller->GetOpController(FilterIndex));
	if (!TestNotNull(TEXT("Filter Bone op controller"), Filter) || !Filter)
	{
		return false;
	}
	Filter->AddBoneToFilter(TEXT("Spine"));
	Filter->AddBoneToFilter(TEXT("Head"));

	const FString AssetName = MakeAssetName(TEXT("RTG_Filter"));
	const TArray<FString> Lines = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(Retargeter, RebuildFolder, AssetName);
	TestTrue(TEXT("The script adds the bones to filter through AddBoneToFilter"), AnyLineContains(Lines, TEXT("op_controller.add_bone_to_filter, 'Head')")));
	TestRetargeterRoundTrip(*this, Retargeter, Lines, AssetName);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterChildOpsTest, "Animation.IKRig.Scripting.PythonEmitter.SetsChildOpsAfterParentIKRig", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterChildOpsTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;
	FAlignableRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	const UIKRetargeter* Retargeter = Fixture.Retargeter.Get();
	if (!TestNotNull(TEXT("Retargeter controller"), Controller) || !Controller || !TestNotNull(TEXT("Retargeter"), Retargeter) || !Retargeter)
	{
		return false;
	}

	// the Run IK Rig op's own IK Rig, on the target mesh, with a chain that has a goal: its child IK Chains op gets settings for that chain
	TStrongObjectPtr<UIKRigDefinition> OpRig(NewObject<UIKRigDefinition>(GetTransientPackage(), NAME_None, RF_Transient));
	UIKRigController* OpRigController = UIKRigController::GetController(OpRig.Get());
	if (!TestNotNull(TEXT("Controller of the op's IK Rig"), OpRigController) || !OpRigController)
	{
		return false;
	}
	OpRigController->SetSkeletalMesh(Fixture.Target.Mesh.Get());
	OpRigController->AddNewGoal(TEXT("HeadGoal"), TEXT("Head"));
	TestEqual(TEXT("The op's IK Rig has the Reach chain"), OpRigController->AddRetargetChain(TEXT("Reach"), TEXT("Spine"), TEXT("Head"), TEXT("HeadGoal")), FName(TEXT("Reach")));

	int32 RunIKRigIndex = INDEX_NONE;
	UIKRetargetRunIKRigController* RunIKRig = FindOpController<UIKRetargetRunIKRigController>(*Controller, RunIKRigIndex);
	if (!TestNotNull(TEXT("Run IK Rig op controller"), RunIKRig) || !RunIKRig)
	{
		return false;
	}
	RunIKRig->SetIKRig(OpRig.Get());
	const FName ParentName = Controller->GetOpName(RunIKRigIndex);
	const FName ChildName = Controller->GetOpName(Controller->AddRetargetOp(FIKRetargetIKChainsOp::StaticStruct(), ParentName));
	const int32 ChildIndex = Controller->GetIndexOfOpByName(ChildName);
	TestTrue(TEXT("The child op is before its parent in the stack"), ChildIndex != INDEX_NONE && ChildIndex < Controller->GetIndexOfOpByName(ParentName));

	FIKRetargetOpBase* ChildOp = Controller->GetRetargetOpByIndex(ChildIndex);
	FIKRetargetIKChainsOp* ChainsOp = ChildOp && ChildOp->GetType() == FIKRetargetIKChainsOp::StaticStruct() ? static_cast<FIKRetargetIKChainsOp*>(ChildOp) : nullptr;
	FRetargetIKChainSettings* Reach = ChainsOp ? ChainsOp->Settings.ChainsToRetarget.FindByPredicate([](const FRetargetIKChainSettings& InChain) { return InChain.TargetChainName == TEXT("Reach"); }) : nullptr;
	if (!TestNotNull(TEXT("The IK Chains op's settings for the Reach chain"), Reach) || !Reach)
	{
		return false;
	}
	Reach->BlendToSource = 0.4;

	const FString AssetName = MakeAssetName(TEXT("RTG_ChildOps"));
	const TArray<FString> Lines = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(Retargeter, RebuildFolder, AssetName);
	const int32 ParentLine = IndexOfLineContaining(Lines, FString::Printf(TEXT("get_op_controller(_op_index('%s'))"), *ParentName.ToString()));
	const int32 ChildLine = IndexOfLineContaining(Lines, FString::Printf(TEXT("get_op_controller(_op_index('%s'))"), *ChildName.ToString()));
	TestTrue(TEXT("The script sets the parent op before its child"), ParentLine != INDEX_NONE && ChildLine > ParentLine);
	TestRetargeterRoundTrip(*this, Retargeter, Lines, AssetName);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigPythonEmitterContainerVariableTest, "Animation.IKRig.Scripting.PythonEmitter.ReportsContainerVariables", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter, TEXT("[Retargeting]"))

bool FIKRigPythonEmitterContainerVariableTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	using namespace UE::IKRigEditor::Tests::PythonEmitter;
	ExpectEmitterRefusalWarnings(*this);

	FScopedTestMount Mount;
	FTestRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	const UIKRetargeter* Retargeter = Fixture.Retargeter.Get();
	if (!TestNotNull(TEXT("Retargeter controller"), Controller) || !Controller || !TestNotNull(TEXT("Retargeter"), Retargeter) || !Retargeter)
	{
		return false;
	}

	// a variable that holds an array of bools, which no script function can make
	const FName Variable = Controller->AddNewVariable(TEXT("Flags"));
	FEdGraphPinType PinType;
	PinType.PinCategory = TEXT("bool");
	PinType.ContainerType = EPinContainerType::Array;
	TestTrue(TEXT("The variable becomes an array of bools"), Controller->SetVariableType(Variable, PinType));
	TestTrue(TEXT("The variable's default value is set"), Controller->SetVariableDefaultValue(Variable, TEXT("(True,False)")));

	const TArray<FString> Unsettable = UIKRigPythonEmitter::GetRetargeterUnsettableFields(Retargeter);
	TestTrue(TEXT("The variable is reported as unsettable"), AnyLineContains(Unsettable, TEXT("Variables['Flags']")));
	const FString AssetName = MakeAssetName(TEXT("RTG_Container"));
	const TArray<FString> Lines = UIKRigPythonEmitter::GenerateRetargeterPythonCommands(Retargeter, RebuildFolder, AssetName);
	TestTrue(TEXT("The script names the variable in a comment"), AnyLineContains(Lines, TEXT("# Not settable through the script API: Variables['Flags']")));
	TestFalse(TEXT("The script does not give the variable a value of a type it cannot make"), AnyLineContains(Lines, TEXT("set_variable_default_value('Flags'")));

	// the script runs to its end, and the variable is the only difference
	TArray<FString> Differences;
	if (RunAndCompare(*this, Retargeter, Lines, AssetName, Differences))
	{
		TestFalse(TEXT("The variable is the only difference"), Differences.ContainsByPredicate([](const FString& InDifference) { return !InDifference.Contains(TEXT("['Flags']")); }));
	}
	return true;
}

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
