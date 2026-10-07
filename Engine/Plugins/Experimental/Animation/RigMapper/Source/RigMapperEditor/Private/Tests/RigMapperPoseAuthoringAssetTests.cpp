// Copyright Epic Games, Inc. All Rights Reserved.

#include "CrossRig/RigMapperAuthoringSetupResolver.h"
#include "CrossRig/RigMapperPoseAuthoringDriver.h"
#include "CrossRig/RigMapperPoseAuthoringTypes.h"
#include "CrossRig/RigMapperPoseAuthoringViewModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/DebugSkelMeshComponent.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraph.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

namespace UE::RigMapper::PoseAuthoring::AssetTests
{
	/** Never reset or consume the interactive editor's transaction history. */
	struct FPrivateUndoBuffer
	{
		UTransactor* Previous;
		UTransBuffer* Buffer;
		FPrivateUndoBuffer()
			: Previous(GEditor->Trans)
			, Buffer(NewObject<UTransBuffer>())
		{
			Buffer->Initialize(4 * 1024 * 1024);
			GEditor->Trans = Buffer;
		}
		~FPrivateUndoBuffer()
		{
			GEditor->Trans = Previous;
		}
	};

	static double PoseDifference(const TArray<FTransform>& Left, const TArray<FTransform>& Right)
	{
		if (Left.Num() != Right.Num())
		{
			return MAX_dbl;
		}
		double Difference = 0.0;
		for (int32 Index = 0; Index < Left.Num(); ++Index)
		{
			Difference = FMath::Max(Difference, FVector::Distance(Left[Index].GetLocation(), Right[Index].GetLocation()));
			Difference = FMath::Max(Difference, Left[Index].GetRotation().AngularDistance(Right[Index].GetRotation()));
		}
		return Difference;
	}

	static TSet<FName> SnapshotLoadedPackageNames()
	{
		TSet<FName> Names;
		for (TObjectIterator<UPackage> It; It; ++It)
		{
			Names.Add(It->GetFName());
		}
		return Names;
	}

	/**
	 * Unloads only packages this test loaded from InDirectory: anything loaded before the test (open
	 * maps, assets in editors) and anything dirty is left alone. Returns the names of test-loaded
	 * packages that are still in memory afterwards, so the caller can report the contamination.
	 */
	static TArray<FString> UnloadPackagesLoadedDuringTest(const FString& InDirectory, const TSet<FName>& InPreExisting)
	{
		TArray<FString> Survivors;
		TArray<UPackage*> Packages;
		for (TObjectIterator<UPackage> It; It; ++It)
		{
			UPackage* Package = *It;
			if (!Package || Package->HasAnyFlags(RF_ClassDefaultObject) || Package == GetTransientPackage()
				|| InPreExisting.Contains(Package->GetFName()))
			{
				continue;
			}
			const FString Loaded = FPaths::ConvertRelativePathToFull(Package->GetLoadedPath().GetLocalFullPath());
			if (Loaded.IsEmpty() || !FPaths::IsUnderDirectory(Loaded, InDirectory))
			{
				continue;
			}
			if (Package->IsDirty())
			{
				Survivors.Add(Package->GetName() + TEXT(" (dirty, kept)"));
				continue;
			}
			Packages.Add(Package);
		}
		if (Packages.IsEmpty())
		{
			return Survivors;
		}
		TArray<TWeakObjectPtr<UPackage>> Watched;
		for (UPackage* Package : Packages)
		{
			Watched.Add(Package);
			ResetLoaders(Package);
			ForEachObjectWithPackage(Package, [](UObject* Object)
			{
				Object->ClearFlags(RF_Standalone);
				return true;
			}, EGetObjectsFlags::IncludeNestedObjects);
			Package->ClearFlags(RF_Standalone);
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		for (const TWeakObjectPtr<UPackage>& Package : Watched)
		{
			if (Package.IsValid())
			{
				Survivors.Add(Package->GetName());
			}
		}
		return Survivors;
	}
}

/** Explicit opt-in: this requires Beehive content and its deformation plugins, not only RigMapper. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperPoseAuthoringAssetDeformationTest,
	"RigMapper.CrossRig.PoseAuthoring.AssetDeformation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperPoseAuthoringAssetDeformationTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::PoseAuthoring::AssetTests;
	FString ContentDirectory;
	if (!FParse::Value(FCommandLine::Get(), TEXT("RigMapperTestContent="), ContentDirectory))
	{
		AddWarning(TEXT("SKIPPED asset-backed deformation test: provide -RigMapperTestContent=<Beehive/Content> with deformation plugins enabled."));
		return true;
	}
	ContentDirectory = FPaths::ConvertRelativePathToFull(ContentDirectory);
	ContentDirectory /= TEXT("");
	if (!ContentDirectory.EndsWith(TEXT("/")))
	{
		ContentDirectory += TEXT("/");
	}
	// The test assets are saved under /Game/Characters/... . A unique mount root would not resolve those
	// hardcoded paths. This test is opt-in via -RigMapperTestContent. UnRegisterMountPoint restores
	// the mapping but does not unload packages, so drop what this test loaded from the folder first.
	const TSet<FName> PreExistingPackages = SnapshotLoadedPackageNames();
	FPackageName::RegisterMountPoint(TEXT("/Game/"), ContentDirectory);
	ON_SCOPE_EXIT
	{
		const TArray<FString> Survivors = UnloadPackagesLoadedDuringTest(ContentDirectory, PreExistingPackages);
		if (!Survivors.IsEmpty())
		{
			AddWarning(FString::Printf(TEXT("%d test-loaded /Game package(s) remain in memory after unmount; restart the editor "
				"before using project /Game assets: %s"), Survivors.Num(), *FString::Join(Survivors, TEXT(", "))));
		}
		FPackageName::UnRegisterMountPoint(TEXT("/Game/"), ContentDirectory);
	};

	const FString RigFolder = TEXT("/Game/Characters/Player/Common/Fortnite_Base_Head/Facials/ControlRigs/");
	const FString LegacyFolder = TEXT("/Game/Characters/Player/Male/Medium/Heads/M_MED_CAU_Jonesy_Head_01/Meshes/");
	const FString ModernFolder = TEXT("/Game/Characters/Player/Male/Medium/Heads/M_MED_Jonesy3L_Head/Meshes/");
	FRigMapperAuthoringRigSettings Settings[2];
	Settings[0].Mesh = FSoftObjectPath(LegacyFolder + TEXT("M_MED_CAU_Jonesy_Head_01.M_MED_CAU_Jonesy_Head_01"));
	Settings[0].PoseAsset = FSoftObjectPath(LegacyFolder
		+ TEXT("M_MED_CAU_Jonesy_Head_01_Facial_Pose_Export_PoseAsset.M_MED_CAU_Jonesy_Head_01_Facial_Pose_Export_PoseAsset"));
	Settings[0].ControlRig = FSoftObjectPath(RigFolder + TEXT("Fortnite_Legacy_Face_CtrlRig.Fortnite_Legacy_Face_CtrlRig"));
	Settings[1].Mesh = FSoftObjectPath(ModernFolder + TEXT("M_MED_Jonesy3L_Head.M_MED_Jonesy3L_Head"));
	Settings[1].ControlRig = FSoftObjectPath(RigFolder + TEXT("Fortnite_3L_Face_CtrlRig.Fortnite_3L_Face_CtrlRig"));
	// The mesh-defaults cache is keyed by path and outlives this temporary /Game mount; runs before the unmount above.
	ON_SCOPE_EXIT
	{
		UE::RigMapper::PoseAuthoring::InvalidateMeshDefaults(Settings[0].Mesh);
		UE::RigMapper::PoseAuthoring::InvalidateMeshDefaults(Settings[1].Mesh);
	};
	// The wizard fills in the mesh's own post-process AnimBlueprint; an empty field now runs none.
	// Drop any entry cached for this path before the remount, then read the mesh just loaded. Both
	// checks are non-fatal so the Legacy rig is still exercised; they name the cause of a later
	// 3Lateral deformation failure.
	UE::RigMapper::PoseAuthoring::InvalidateMeshDefaults(Settings[1].Mesh);
	if (TestNotNull(TEXT("3Lateral mesh loads from the test content"), Cast<USkeletalMesh>(Settings[1].Mesh.TryLoad())))
	{
		Settings[1].PostProcessAnimBlueprint =
			UE::RigMapper::PoseAuthoring::DiscoverMeshDefaults(Settings[1].Mesh).PostProcessAnimBlueprint;
		TestFalse(TEXT("3Lateral mesh has a post-process AnimBlueprint (its RigLogic deformation runs there)"),
			Settings[1].PostProcessAnimBlueprint.IsNull());
	}

	FRigMapperPoseAuthoringScene Scene;
	Scene.SetActive(false);
	for (int32 RigIndex = 0; RigIndex < 2; ++RigIndex)
	{
		for (const ERigMapperAuthoringProvider Provider : {ERigMapperAuthoringProvider::RawCurves, ERigMapperAuthoringProvider::ControlCurves})
		{
			Settings[RigIndex].Provider = Provider;
			const FString Context = FString::Printf(TEXT("%s %s"), RigIndex == 0 ? TEXT("Legacy") : TEXT("3Lateral"),
				Provider == ERigMapperAuthoringProvider::RawCurves ? TEXT("raw") : TEXT("controls"));
			FRigMapperPoseAuthoringDriver Driver;
			FRigMapperAuthoringSide Side;
			FString Error;
			// Initialize fills Error; calling it inside the TestTrue message would read Error
			// before the call's other argument (the message) is guaranteed to have been evaluated.
			const bool bInitialized = Driver.Initialize(Scene, Settings[RigIndex], Side, Error);
			if (!TestTrue(Context + TEXT(" initialize: ") + Error, bInitialized))
			{
				AddError(Context + TEXT(": ") + Error);
				continue;
			}
			const TArray<FTransform> Neutral = Driver.GetComponent()->GetComponentSpaceTransforms();
			TestTrue(Context + TEXT(" has evaluated bones"), Neutral.Num() > 1);
			bool bFoundDrive = false;
			for (int32 ChannelIndex = 0; ChannelIndex < Side.Channels.Num(); ++ChannelIndex)
			{
				const FRigMapperAuthoringChannel& Channel = Side.Channels[ChannelIndex];
				if (!Channel.Name.Contains(TEXT("jaw"), ESearchCase::IgnoreCase)
					&& !Channel.Name.Contains(TEXT("brow"), ESearchCase::IgnoreCase))
				{
					continue;
				}
				FRigMapperAuthoringSide Posed = Side;
				FRigMapperAuthoringChannel& PosedChannel = Posed.Channels[ChannelIndex];
				PosedChannel.Value = Channel.SliderMin + (Channel.SliderMax - Channel.SliderMin) * 0.7;
				if (!Driver.ApplyPose(Posed, Error))
				{
					continue;
				}
				const TArray<FTransform> First = Driver.GetComponent()->GetComponentSpaceTransforms();
				const double Difference = PoseDifference(Neutral, First);
				if (Difference > 1.e-5 && Difference < MAX_dbl)
				{
					bFoundDrive = true;
					AddInfo(FString::Printf(TEXT("%s: %s=%.6g changes bones by %.6g"), *Context, *Channel.Name,
						PosedChannel.Value, Difference));
					TestTrue(Context + TEXT(" repeated pose applies"), Driver.ApplyPose(Posed, Error));
					TestTrue(Context + TEXT(" repeated pose is stable"),
						PoseDifference(First, Driver.GetComponent()->GetComponentSpaceTransforms()) < 1.e-4);
					TestTrue(Context + TEXT(" neutral applies"), Driver.ApplyPose(Side, Error));
					TestTrue(Context + TEXT(" neutral is restored"),
						PoseDifference(Neutral, Driver.GetComponent()->GetComponentSpaceTransforms()) < 1.e-4);
					break;
				}
				TestTrue(Context + TEXT(" restoring the unposed side applies"), Driver.ApplyPose(Side, Error));
			}
			TestTrue(Context + TEXT(" a facial channel produces bone deformation"), bFoundDrive);
		}
	}

	// Exercise the same session API used by the wizard, including independent reference posing and graph emission.
	URigMapperDefinition* Definition = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	URigMapperDefinitionEditorGraph* Graph = NewObject<URigMapperDefinitionEditorGraph>(Definition, NAME_None, RF_Transactional);
	Graph->Initialize(Definition);
	Graph->RebuildGraph();
	Settings[0].Provider = ERigMapperAuthoringProvider::RawCurves;
	Settings[1].Provider = ERigMapperAuthoringProvider::RawCurves;
	Settings[0].ControlRig.Reset();
	Settings[1].ControlRig.Reset();
	FRigMapperPoseAuthoringViewModel Session(Graph);
	Session.SetActive(false);
	if (!TestTrue(TEXT("Wizard configures both isolated rigs"), Session.Configure(Settings[0], Settings[1])))
	{
		AddError(Session.GetStatus());
		return false;
	}
	const FBox PairBounds = Session.GetPreviewBounds();
	TestTrue(TEXT("Two displayed rigs are centered horizontally"), FMath::IsNearlyZero(PairBounds.GetCenter().X, 1.e-5));
	TestTrue(TEXT("Visible mesh bottoms are aligned rather than skeleton origins"), FMath::IsNearlyZero(PairBounds.Min.Z, 1.e-5));
	USkeletalMesh* SourceMesh = Cast<USkeletalMesh>(Settings[0].Mesh.ResolveObject());
	USkeletalMesh* TargetMesh = Cast<USkeletalMesh>(Settings[1].Mesh.ResolveObject());
	if (TestNotNull(TEXT("Configured source mesh is loaded"), SourceMesh)
		&& TestNotNull(TEXT("Configured target mesh is loaded"), TargetMesh))
	{
		const FVector SourceSize = SourceMesh->GetImportedBounds().BoxExtent * 2.0;
		const FVector TargetSize = TargetMesh->GetImportedBounds().BoxExtent * 2.0;
		const double Gap = FMath::Max(FMath::Max(SourceSize.X, TargetSize.X) * 0.15, 0.1);
		TestTrue(TEXT("Rig spacing uses visible widths, not full-body sphere radii"),
			FMath::IsNearlyEqual(PairBounds.GetSize().X, SourceSize.X + TargetSize.X + Gap, 1.e-4));
		TestTrue(TEXT("Framing height excludes skeleton-origin padding"),
			FMath::IsNearlyEqual(PairBounds.GetSize().Z, FMath::Max(SourceSize.Z, TargetSize.Z), 1.e-4));
	}
	const FString SourceName = TEXT("L_brow_up_pose");
	const FString UnusedSourceName = TEXT("R_brow_up_pose");
	const FString TargetName = TEXT("CTRL_expressions_browDownL");
	TestFalse(TEXT("Fresh rigs start from their rest-pose neutral"), Session.HasCustomNeutral());
	TestEqual(TEXT("Guidance starts with channel selection"), Session.GetReadiness().Step, 1);
	Session.SetChannelIncluded(true, SourceName, true);
	Session.SetChannelIncluded(true, UnusedSourceName, true);
	Session.SetChannelIncluded(false, TargetName, true);
	TestEqual(TEXT("Guidance asks to pose both rigs"), Session.GetReadiness().Step, 2);
	TestTrue(TEXT("Source slider drives independently"), Session.SetChannelValue(true, SourceName, 0.5));
	const FRigMapperAuthoringChannel* TargetBefore = Session.FindChannel(false, TargetName);
	if (TestNotNull(TEXT("Target channel exists"), TargetBefore))
	{
		TestEqual(TEXT("Source edit never overwrites desired target"), TargetBefore->Value, TargetBefore->NeutralValue);
	}
	TestTrue(TEXT("Guidance names the rig that still needs posing"), Session.GetReadiness().Message.Contains(TEXT("target rig")));
	TestTrue(TEXT("Desired target slider drives independently"), Session.SetChannelValue(false, TargetName, 0.3));
	TestEqual(TEXT("Guidance asks to add the example"), Session.GetReadiness().Step, 3);

	TestTrue(TEXT("A custom neutral can be captured before examples"), Session.SetCurrentPoseAsNeutral());
	TestTrue(TEXT("Captured neutral is reported as custom"), Session.HasCustomNeutral());
	TestTrue(TEXT("Custom neutral can be reverted"), Session.RevertNeutralToRest());
	TestFalse(TEXT("Reverted neutral matches rest"), Session.HasCustomNeutral());
	TestEqual(TEXT("Reverting keeps the current pose as a posed example candidate"), Session.GetReadiness().Step, 3);

	TestTrue(TEXT("Add paired example"), Session.AddExample(TEXT("Brow example")));
	TestTrue(TEXT("Adding warns about a source left at neutral"), Session.GetStatus().Contains(UnusedSourceName));
	TestFalse(TEXT("Neutral is locked once examples exist"), Session.RevertNeutralToRest());
	const FRigMapperPoseAuthoringViewModel::FReadiness Blocked = Session.GetReadiness();
	TestFalse(TEXT("An unmoved source blocks review"), Blocked.bReady);
	TestTrue(TEXT("The unmoved source is offered for exclusion"),
		Blocked.UnusedSources.Num() == 1 && Blocked.UnusedSources[0] == UnusedSourceName);
	Session.ExcludeChannels(true, Blocked.UnusedSources);
	TestTrue(TEXT("Excluding the unused source makes the group ready"), Session.GetReadiness().bReady);
	TestEqual(TEXT("Guidance advances to review"), Session.GetReadiness().Step, 4);
	if (!TestTrue(TEXT("Review a one-to-one proposal"), Session.BuildProposal()))
	{
		AddError(Session.GetStatus());
		return false;
	}
	if (!TestTrue(TEXT("Proposal drives a separate mapped target"), Session.CompareProposal(true)))
	{
		AddError(Session.GetStatus());
		return false;
	}
	const FBox ComparisonBounds = Session.GetPreviewBounds();
	TestTrue(TEXT("Three-rig comparison stays horizontally centered"), FMath::IsNearlyZero(ComparisonBounds.GetCenter().X, 1.e-5));
	TestTrue(TEXT("Commit is enabled after successful comparison"), Session.CanCommitProposal());
	if (!GEditor || GEditor->IsTransactionActive())
	{
		// Only the transaction-dependent block is skipped; save/load and Animation Frame run regardless.
		AddWarning(TEXT("SKIPPED the isolated commit and graph-content assertions: an idle editor is required."));
	}
	else
	{
		{
			FPrivateUndoBuffer Undo;
			TestTrue(TEXT("Commit adds graph nodes"), Session.CommitProposal(false));
		}
		TestTrue(TEXT("Retiring the mapped rig restores the original pair placement"), Session.GetPreviewBounds().Equals(PairBounds, 1.e-4));
		TestTrue(TEXT("Runtime definition remains unchanged until normal save"), Definition->Outputs.IsEmpty());
		URigMapperDefinition* Compiled = NewObject<URigMapperDefinition>();
		Graph->ApplyToDefinition(Compiled);
		TestTrue(TEXT("Graph contains authored output"), Compiled->Outputs.Contains(TargetName));
	}
	const FString SessionPath = FPaths::ProjectSavedDir() / (TEXT("PoseAuthoringTest_") + FGuid::NewGuid().ToString() + TEXT(".json"));
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*SessionPath);
	};
	TestTrue(TEXT("Wizard session saves"), Session.SaveSession(SessionPath));
	TestTrue(TEXT("Change source after saving"), Session.SetChannelValue(true, SourceName, 0.8));
	TestTrue(TEXT("Wizard session loads without losing examples"), Session.LoadSession(SessionPath));
	TestEqual(TEXT("Example retained"), Session.GetSession().Examples.Num(), 1);
	const FRigMapperAuthoringChannel* ReloadedTarget = Session.FindChannel(false, TargetName);
	if (!TestNotNull(TEXT("Reload retained the target channel"), ReloadedTarget))
	{
		return false;
	}
	TestTrue(TEXT("Reload retains native-float target value"),
		FMath::IsNearlyEqual(ReloadedTarget->Value, static_cast<double>(0.3f), 1.e-8));
	TestTrue(TEXT("Exact example replay"), Session.RestoreExample(0));

	FRigMapperAuthoringRigSettings FrameSettings = Settings[1];
	FrameSettings.Provider = ERigMapperAuthoringProvider::AnimationFrame;
	// The wizard clears hidden fields when a provider is picked; the fixture must match that state.
	FrameSettings.ControlRig.Reset();
	FrameSettings.Animation = FSoftObjectPath(
		TEXT("/Game/Beehive/RigMapper/Test/AnimSequences/FN_3L_lipsync01.FN_3L_lipsync01"));
	FrameSettings.TimeSeconds = 0.25;
	if (!TestTrue(TEXT("Wizard configures independent animation-frame providers"), Session.Configure(FrameSettings, FrameSettings)))
	{
		AddError(Session.GetStatus());
		return false;
	}
	if (!TestTrue(TEXT("Animation exposes channels"), !Session.GetSide(true).Channels.IsEmpty()))
	{
		return false;
	}
	const FString FrameChannel = Session.GetSide(true).Channels[0].Name;
	TestTrue(TEXT("Source frame freezes"), Session.FreezeAnimation(true));
	TestTrue(TEXT("Target frame freezes"), Session.FreezeAnimation(false));
	TestTrue(TEXT("Frozen source accepts edits"), Session.SetChannelValue(true, FrameChannel, 0.15));
	TestTrue(TEXT("Current frames can define a custom neutral"), Session.SetCurrentPoseAsNeutral());
	const FRigMapperPoseValue* CustomNeutralValue = Session.GetSide(true).Neutral.FindValue(FrameChannel);
	if (!TestNotNull(TEXT("Custom neutral recorded the frozen channel"), CustomNeutralValue))
	{
		return false;
	}
	const double CustomNeutral = CustomNeutralValue->Value;
	const FDateTime NeutralTimestamp = Session.GetSide(true).Neutral.CapturedAtUtc;
	Session.SetChannelIncluded(true, FrameChannel, true);
	Session.SetChannelIncluded(false, FrameChannel, true);
	TestTrue(TEXT("Edit away from custom neutral"), Session.SetChannelValue(true, FrameChannel, 0.35));
	TestTrue(TEXT("Record original frame plus full replay pose"), Session.AddExample(TEXT("Frame A")));
	const double OriginalTime = Session.GetSide(true).Settings.TimeSeconds;
	TestTrue(TEXT("Sample another frame"), Session.SampleAnimation(true, 0.75));
	const FRigMapperPoseValue* SampledNeutral = Session.GetSide(true).Neutral.FindValue(FrameChannel);
	if (!TestNotNull(TEXT("Neutral still present after resampling"), SampledNeutral))
	{
		return false;
	}
	TestEqual(TEXT("Resampling preserves authored neutral"), SampledNeutral->Value, CustomNeutral);
	TestEqual(TEXT("Resampling preserves neutral provenance"), Session.GetSide(true).Neutral.CapturedAtUtc, NeutralTimestamp);
	if (!TestTrue(TEXT("Animation example recalls original frame"), Session.RestoreExample(0)))
	{
		AddError(Session.GetStatus());
		return false;
	}
	TestEqual(TEXT("Original frame time restored"), Session.GetSide(true).Settings.TimeSeconds, OriginalTime);
	const FRigMapperAuthoringChannel* RestoredFrameChannel = Session.FindChannel(true, FrameChannel);
	if (!TestNotNull(TEXT("Recalled example retained the frozen channel"), RestoredFrameChannel))
	{
		return false;
	}
	TestEqual(TEXT("Original edited curve restored"), RestoredFrameChannel->Value, static_cast<double>(0.35f));
	if (!TestTrue(TEXT("Save frozen-frame session"), Session.SaveSession(SessionPath)))
	{
		AddError(Session.GetStatus());
		return false;
	}
	if (!TestTrue(TEXT("Reload frozen-frame session"), Session.LoadSession(SessionPath)))
	{
		AddError(Session.GetStatus());
		return false;
	}
	if (!TestTrue(TEXT("Resample loaded session"), Session.SampleAnimation(true, 0.75)))
	{
		AddError(Session.GetStatus());
		return false;
	}
	const FRigMapperPoseValue* ReloadedNeutral = Session.GetSide(true).Neutral.FindValue(FrameChannel);
	if (!TestNotNull(TEXT("Loaded neutral remains present"), ReloadedNeutral))
	{
		return false;
	}
	TestEqual(TEXT("Loaded custom neutral survives sampling"), ReloadedNeutral->Value, CustomNeutral);
	Session.Shutdown();
	return true;
}

#endif
