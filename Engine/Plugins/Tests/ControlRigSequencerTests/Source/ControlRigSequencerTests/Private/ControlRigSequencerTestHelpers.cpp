// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigSequencerTestHelpers.h"

#include "Channels/MovieSceneChannelProxy.h"
#include "Components/SkeletalMeshComponent.h"
#include "ControlRig.h"
#include "ControlRigAssetFactory.h"
#include "ControlRigBlueprintFactory.h"
#include "ControlRigBlueprintLegacy.h"
#include "ControlRigEditorAsset.h"
#include "ControlRigRuntimeAsset.h"
#include "ControlRigSequencerEditorLibrary.h"
#include "EulerTransform.h"
#include "ExtensionLibraries/MovieSceneBindingExtensions.h"
#include "ExtensionLibraries/MovieSceneSectionExtensions.h"
#include "HAL/IConsoleManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "ModularTest.h"
#include "MovieSceneSection.h"
#include "MovieSceneSequencePlayer.h"
#include "MovieSceneTrack.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "RigVMBlueprintLegacy.h"
#include "RigVMCore/RigVMStruct.h"
#include "RigVMEditorAsset.h"
#include "RigVMModel/RigVMController.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Units/Execution/RigUnit_BeginExecution.h"
#include "Units/Execution/RigUnit_InverseExecution.h"
#include "Units/Hierarchy/RigUnit_GetTransform.h"
#include "Units/Hierarchy/RigUnit_SetTransform.h"
#include "Units/RigUnit.h"

namespace UE::ControlRigSequencerTests
{
	const TCHAR* const SkeletalCubeMeshPath = TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube");
	const TCHAR* const BipedMeshPath = TEXT("/ControlRigModules/Modules/Meshes/SKM_Biped_Template.SKM_Biped_Template");
	const TCHAR* const TestContentFolder = TEXT("/Game/Automation/ControlRigSequencerTests");

	namespace
	{
		/** True: new Control Rigs are Control Rig Runtime assets; false: Control Rig Blueprints. */
		const TCHAR* const BlueprintIndependentAssetsCVarName = TEXT("RigVM.BlueprintIndependentAssets");

		IConsoleVariable* FindBlueprintIndependentAssetsCVar()
		{
			return IConsoleManager::Get().FindConsoleVariable(BlueprintIndependentAssetsCVarName);
		}

		/** The editor data of a new rig: the editor-only object of a Control Rig Runtime asset, or the Control Rig Blueprint itself. */
		FControlRigAssetInterfacePtr GetControlRigEditorAsset(UObject* RigAsset)
		{
			if (UControlRigRuntimeAsset* RuntimeAsset = Cast<UControlRigRuntimeAsset>(RigAsset))
			{
				return RuntimeAsset->GetEditorOnlyData();
			}
			return RigAsset;
		}

		/** The Forward Solve event node of the rig's main graph, which a new rig may not have until its editor opens. */
		URigVMNode* FindOrAddForwardsSolveNode(URigVMController& Controller)
		{
			if (!Controller.GetAllEventNames().Contains(FRigUnit_BeginExecution::EventName))
			{
				return Controller.AddUnitNode(FRigUnit_BeginExecution::StaticStruct(), FRigUnit::GetMethodName(), FVector2D::ZeroVector, FString(), /*bSetupUndoRedo*/ false);
			}
			for (URigVMNode* Node : Controller.GetGraph()->GetNodes())
			{
				if (Node->GetEventName() == FRigUnit_BeginExecution::EventName)
				{
					return Node;
				}
			}
			return nullptr;
		}

		FString ExportElementKey(const FRigElementKey& Key)
		{
			FString KeyText;
			FRigElementKey::StaticStruct()->ExportText(KeyText, &Key, nullptr, nullptr, PPF_None, nullptr);
			return KeyText;
		}

		/** Adds the controls; each control that drives a bone starts at the bone's reference pose. */
		void AddControls(URigHierarchyController& HierarchyController, const TArray<FRigControlDescription>& Controls)
		{
			const URigHierarchy* Hierarchy = HierarchyController.GetHierarchy();
			FRigControlSettings ControlSettings;
			ControlSettings.ControlType = ERigControlType::EulerTransform;
			ControlSettings.AnimationType = ERigControlAnimationType::AnimationControl;

			for (const FRigControlDescription& Control : Controls)
			{
				FRigElementKey ParentKey;
				FTransform OffsetTransform = FTransform::Identity;
				if (!Control.DrivenBone.IsNone())
				{
					const FRigElementKey BoneKey(Control.DrivenBone, ERigElementType::Bone);
					TEST_ASSERT_TRUE(*FString::Printf(TEXT("The rig has the bone %s for control %s"), *Control.DrivenBone.ToString(), *Control.Name.ToString()), Hierarchy->Contains(BoneKey));
					OffsetTransform = Hierarchy->GetInitialLocalTransform(BoneKey);
					ParentKey = Control.ParentControl.IsNone() ? Hierarchy->GetFirstParent(BoneKey) : FRigElementKey(Control.ParentControl, ERigElementType::Control);
				}
				const FRigElementKey ControlKey = HierarchyController.AddControl(Control.Name, ParentKey, ControlSettings, ControlSettings.GetIdentityValue(), OffsetTransform);
				TEST_ASSERT_TRUE(*FString::Printf(TEXT("The rig gets the control %s"), *Control.Name.ToString()), ControlKey.IsValid());
			}
		}

		/** In the Forward Solve event, sets each driven bone's global transform to its control's, in the order of the controls. */
		void AddForwardsSolveBoneDrivers(URigVMController& Controller, const TArray<FRigControlDescription>& Controls)
		{
			const URigVMNode* ForwardsSolveNode = FindOrAddForwardsSolveNode(Controller);
			TEST_ASSERT_VALID(TEXT("The rig has a Forward Solve event"), ForwardsSolveNode);
			if (!ForwardsSolveNode)
			{
				return;
			}

			FString PreviousExecutePinPath = ForwardsSolveNode->GetName() + TEXT(".") + FRigVMStruct::ExecutePinName.ToString();
			double NodeX = 300.0;
			for (const FRigControlDescription& Control : Controls)
			{
				if (Control.DrivenBone.IsNone())
				{
					continue;
				}
				const URigVMNode* GetControlNode = Controller.AddUnitNode(FRigUnit_GetTransform::StaticStruct(), FRigUnit::GetMethodName(), FVector2D(NodeX, 300.0), FString(), /*bSetupUndoRedo*/ false);
				const URigVMNode* SetBoneNode = Controller.AddUnitNode(FRigUnit_SetTransform::StaticStruct(), FRigUnit::GetMethodName(), FVector2D(NodeX, 0.0), FString(), /*bSetupUndoRedo*/ false);
				TEST_ASSERT_TRUE(*FString::Printf(TEXT("The Forward Solve gets the nodes that drive %s"), *Control.DrivenBone.ToString()), GetControlNode && SetBoneNode);
				if (!GetControlNode || !SetBoneNode)
				{
					return;
				}
				const FString GetControlNodeName = GetControlNode->GetName();
				const FString SetBoneNodeName = SetBoneNode->GetName();
				const bool bIsWired =
					Controller.SetPinDefaultValue(GetControlNodeName + TEXT(".Item"), ExportElementKey(FRigElementKey(Control.Name, ERigElementType::Control)), /*bResizeArrays*/ true, /*bSetupUndoRedo*/ false)
					&& Controller.SetPinDefaultValue(SetBoneNodeName + TEXT(".Item"), ExportElementKey(FRigElementKey(Control.DrivenBone, ERigElementType::Bone)), /*bResizeArrays*/ true, /*bSetupUndoRedo*/ false)
					&& Controller.AddLink(GetControlNodeName + TEXT(".Transform"), SetBoneNodeName + TEXT(".Value"), /*bSetupUndoRedo*/ false)
					&& Controller.AddLink(PreviousExecutePinPath, SetBoneNodeName + TEXT(".") + FRigVMStruct::ExecutePinName.ToString(), /*bSetupUndoRedo*/ false);
				TEST_ASSERT_TRUE(*FString::Printf(TEXT("The Forward Solve sets %s from %s"), *Control.DrivenBone.ToString(), *Control.Name.ToString()), bIsWired);
				PreviousExecutePinPath = SetBoneNodeName + TEXT(".") + FRigVMStruct::ExecutePinName.ToString();
				NodeX += 300.0;
			}
		}

		/** Adds a graph to the rig, through the public AddModel of a Control Rig Blueprint or a Control Rig Runtime asset's editor data. */
		URigVMGraph* AddRigGraph(UObject* EditorAsset, const TCHAR* GraphName)
		{
			if (URigVMBlueprint* RigBlueprint = Cast<URigVMBlueprint>(EditorAsset))
			{
				return RigBlueprint->AddModel(GraphName, /*bSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false);
			}
			URigVMEditorAsset* RigVMEditorAsset = Cast<URigVMEditorAsset>(EditorAsset);
			return RigVMEditorAsset ? RigVMEditorAsset->AddModel(GraphName, /*bSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false) : nullptr;
		}

		void AddBackwardsSolveEvent(IRigVMEditorAssetInterface& RigVMAsset)
		{
			URigVMGraph* BackwardsSolveGraph = AddRigGraph(RigVMAsset.GetObject(), TEXT("Backward Solve"));
			URigVMController* BackwardsSolveController = BackwardsSolveGraph ? RigVMAsset.GetOrCreateController(BackwardsSolveGraph) : nullptr;
			TEST_ASSERT_VALID(TEXT("The rig gets a Backwards Solve event"), BackwardsSolveController
				? BackwardsSolveController->AddUnitNode(FRigUnit_InverseExecution::StaticStruct(), FRigUnit::GetMethodName(), FVector2D(200.0, 400.0), TEXT("BackwardsSolve"), /*bSetupUndoRedo*/ false)
				: nullptr);
		}
	}

	TArray<FName> GetBipedLeftArmBones()
	{
		return { TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l") };
	}

	TArray<FName> GetBipedRightArmBones()
	{
		return { TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r") };
	}

	FString MakeTestContentRoot()
	{
		return FString(TestContentFolder) / FGuid::NewGuid().ToString();
	}

	TArray<FString> GetTestContentFolders()
	{
		TArray<FString> Folders;
		// "/Game/" for TestContentFolder, without its trailing slash; empty when no mount point contains TestContentFolder.
		FString MountRoot = FPackageName::GetPackageMountPoint(TestContentFolder, /*InWithoutSlashes*/ false).ToString();
		MountRoot.RemoveFromEnd(TEXT("/"));
		if (MountRoot.IsEmpty())
		{
			return Folders;
		}
		for (FString Folder = TestContentFolder; Folder.StartsWith(MountRoot + TEXT("/")); Folder = FPackageName::GetLongPackagePath(Folder))
		{
			Folders.Add(Folder);
		}
		return Folders;
	}

	const TCHAR* LexToString(EControlRigAssetType AssetType)
	{
		return AssetType == EControlRigAssetType::Blueprint ? TEXT("Control Rig Blueprint") : TEXT("Control Rig Runtime asset");
	}

	EControlRigAssetType GetNewControlRigAssetType()
	{
		const IConsoleVariable* BlueprintIndependentAssetsCVar = FindBlueprintIndependentAssetsCVar();
		return BlueprintIndependentAssetsCVar && !BlueprintIndependentAssetsCVar->GetBool() ? EControlRigAssetType::Blueprint : EControlRigAssetType::RuntimeAsset;
	}

	FScopedNewControlRigAssetType::FScopedNewControlRigAssetType(EControlRigAssetType AssetType)
		: BlueprintIndependentAssetsCVar(FindBlueprintIndependentAssetsCVar())
	{
		TEST_REQUIRE_TRUE(*FString::Printf(TEXT("The console variable %s exists"), BlueprintIndependentAssetsCVarName), BlueprintIndependentAssetsCVar != nullptr);
		bPreviousBlueprintIndependentAssets = BlueprintIndependentAssetsCVar->GetBool();
		BlueprintIndependentAssetsCVar->Set(AssetType == EControlRigAssetType::RuntimeAsset, ECVF_SetByCode);
	}

	FScopedNewControlRigAssetType::~FScopedNewControlRigAssetType()
	{
		if (BlueprintIndependentAssetsCVar)
		{
			BlueprintIndependentAssetsCVar->Set(bPreviousBlueprintIndependentAssets, ECVF_SetByCode);
		}
	}

	FName MakeFKControlName(FName Bone, const TCHAR* ControlNameSuffix)
	{
		return *FString::Printf(TEXT("%s%s"), *Bone.ToString(), ControlNameSuffix);
	}

	TArray<FRigControlDescription> MakeFKChainControls(TConstArrayView<FName> BoneChain, const TCHAR* ControlNameSuffix)
	{
		TArray<FRigControlDescription> Controls;
		FName ParentControl = NAME_None;
		for (const FName Bone : BoneChain)
		{
			const FName ControlName = MakeFKControlName(Bone, ControlNameSuffix);
			Controls.Add({ ControlName, Bone, ParentControl });
			ParentControl = ControlName;
		}
		return Controls;
	}

	UObject* CreateControlRigAsset(const FString& AssetPath, const FControlRigDescription& Description)
	{
		// The Content Browser offers only the factory that matches RigVM.BlueprintIndependentAssets (CanCreateNew).
		const EControlRigAssetType AssetType = GetNewControlRigAssetType();
		UControlRigBlueprint* RigBlueprint = nullptr;
		UObject* RigAsset = nullptr;
		if (AssetType == EControlRigAssetType::Blueprint)
		{
			RigBlueprint = UControlRigBlueprintFactory::CreateNewControlRigAsset(AssetPath);
			RigAsset = RigBlueprint;
		}
		else
		{
			RigAsset = UControlRigAssetFactory::CreateNewControlRigAsset(AssetPath);
		}
		TEST_ASSERT_TRUE(*FString::Printf(TEXT("The new rig %s is a %s"), *GetPathNameSafe(RigAsset), LexToString(AssetType)),
			AssetType == EControlRigAssetType::Blueprint ? RigAsset != nullptr : RigAsset && RigAsset->IsA<UControlRigRuntimeAsset>());
		const FControlRigAssetInterfacePtr EditorAsset = GetControlRigEditorAsset(RigAsset);
		const FRigVMEditorAssetInterfacePtr RigVMAsset = EditorAsset ? EditorAsset->GetRigVMAssetInterface() : nullptr;
		URigHierarchyController* HierarchyController = EditorAsset ? EditorAsset->GetHierarchyController() : nullptr;
		if (!RigVMAsset || !HierarchyController)
		{
			return nullptr;
		}

		HierarchyController->ImportBones(Description.SkeletalMesh, NAME_None, /*bReplaceExistingBones*/ true, /*bRemoveObsoleteBones*/ true, /*bSelectBones*/ false);
		AddControls(*HierarchyController, Description.Controls);
		if (Description.Controls.ContainsByPredicate([](const FRigControlDescription& Control) { return !Control.DrivenBone.IsNone(); }))
		{
			URigVMController* ForwardsSolveController = RigVMAsset->GetOrCreateController();
			TEST_ASSERT_VALID(TEXT("The rig's main graph has a controller"), ForwardsSolveController);
			if (ForwardsSolveController)
			{
				AddForwardsSolveBoneDrivers(*ForwardsSolveController, Description.Controls);
			}
		}
		if (Description.bWithBackwardsSolve)
		{
			AddBackwardsSolveEvent(*RigVMAsset);
		}

		RigVMAsset->RecompileVM();
		if (RigBlueprint)
		{
			FKismetEditorUtilities::CompileBlueprint(RigBlueprint);
		}
		else if (URigVMEditorAsset* RigVMEditorAsset = Cast<URigVMEditorAsset>(EditorAsset.GetObject()))
		{
			RigVMEditorAsset->CompileBlueprint();
		}
		return RigAsset;
	}

	TArray<UMovieSceneTrack*> FindControlRigTracks(const FMovieSceneBindingProxy& Binding)
	{
		return UMovieSceneBindingExtensions::FindTracksByType(Binding, UMovieSceneControlRigParameterTrack::StaticClass());
	}

	int32 CountKeys(const UMovieSceneSection* Section)
	{
		int32 NumKeys = 0;
		for (const FMovieSceneChannelEntry& ChannelEntry : Section->GetChannelProxy().GetAllEntries())
		{
			for (const FMovieSceneChannel* Channel : ChannelEntry.GetChannels())
			{
				NumKeys += Channel->GetNumKeys();
			}
		}
		return NumKeys;
	}

	FString FormatSectionRanges(const UMovieSceneTrack* Track)
	{
		TArray<FString> SectionRanges;
		for (UMovieSceneSection* Section : Track->GetAllSections())
		{
			const FString StartFrame = UMovieSceneSectionExtensions::HasStartFrame(Section) ? FString::FromInt(UMovieSceneSectionExtensions::GetStartFrame(Section)) : TEXT("None");
			const FString EndFrame = UMovieSceneSectionExtensions::HasEndFrame(Section) ? FString::FromInt(UMovieSceneSectionExtensions::GetEndFrame(Section)) : TEXT("None");
			SectionRanges.Add(FString::Printf(TEXT("(%s, %s)"), *StartFrame, *EndFrame));
		}
		return FString::Printf(TEXT("[%s]"), *FString::Join(SectionRanges, TEXT(", ")));
	}

	void KeyControlEulerTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, int32 DisplayFrame, const FEulerTransform& Value)
	{
		UControlRigSequencerEditorLibrary::SetLocalControlRigEulerTransform(LevelSequence, ControlRig, ControlName, FFrameNumber(DisplayFrame), Value, EMovieSceneTimeUnit::DisplayRate, /*bSetKey*/ true);
	}

	FEulerTransform GetControlEulerTransformAtFrame(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, int32 DisplayFrame)
	{
		return UControlRigSequencerEditorLibrary::GetLocalControlRigEulerTransform(LevelSequence, ControlRig, ControlName, FFrameNumber(DisplayFrame), EMovieSceneTimeUnit::DisplayRate);
	}

	void EvaluateSequencerAtFrame(int32 DisplayFrame)
	{
		ULevelSequenceEditorBlueprintLibrary::SetGlobalPosition(FMovieSceneSequencePlaybackParams(FFrameTime(DisplayFrame), EUpdatePositionMethod::Jump), EMovieSceneTimeUnit::DisplayRate);
		ULevelSequenceEditorBlueprintLibrary::ForceUpdate();
	}

	FTransform GetEvaluatedRigBoneTransform(UControlRig* ControlRig, FName BoneName, int32 DisplayFrame)
	{
		// Sequencer's evaluation sets the rig's control values; the rig runs its Forward Solve when its mesh animates, so run it here.
		EvaluateSequencerAtFrame(DisplayFrame);
		ControlRig->Evaluate_AnyThread();
		return ControlRig->GetHierarchy()->GetGlobalTransform(FRigElementKey(BoneName, ERigElementType::Bone));
	}

	FTransform GetEvaluatedMeshBoneTransform(USkeletalMeshComponent* SkeletalMeshComponent, FName BoneName, int32 DisplayFrame)
	{
		// Tick the mesh's animation once, as the editor viewport does after Sequencer evaluates, so its pose is the rig's output.
		EvaluateSequencerAtFrame(DisplayFrame);
		SkeletalMeshComponent->TickAnimation(0.0f, /*bNeedsValidRootMotion*/ false);
		SkeletalMeshComponent->RefreshBoneTransforms();
		SkeletalMeshComponent->FinalizeBoneTransform();
		return SkeletalMeshComponent->GetBoneTransform(SkeletalMeshComponent->GetBoneIndex(BoneName), FTransform::Identity);
	}
}
