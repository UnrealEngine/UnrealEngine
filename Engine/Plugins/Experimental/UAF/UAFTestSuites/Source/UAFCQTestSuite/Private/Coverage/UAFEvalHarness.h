// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

// Shared numeric-pose harness for the A1 coverage tests.
//
// FUAFAnimNodeEvalCQTests drives its system through FSystemReference test seams that are friend-gated to that one class,
// so this harness instead runs the same Run Anim Node -> Write System Output system through the public host path:
// a transient game world, an actor with a USkeletalMeshComponent and a UUAFComponent, and real World->Tick calls with a
// fixed delta time. The retained output pose is read back through the public FUAFWeakSystemReference::ReadComponent.

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Curves/RichCurve.h"
#include "EdGraph/EdGraph.h"
#include "Internationalization/Internationalization.h"
#include "Math/NumericLimits.h"
#include "Math/Quat.h"
#include "Misc/FrameRate.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "ReferenceSkeleton.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "Templates/Function.h"
#include "Templates/NonNullPointer.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UAFTestsUtilities.h"

#include "AnimNextRigVMAsset.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "AnimNode/RigUnit_RunAnimNode_v2.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Features/IModularFeatures.h"
#include "Animation/AnimationAsset.h"
#include "Animation/AnimSequence.h"
#include "Animation/AttributeId.h"
#include "Animation/AttributeReference.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "Animation/Skeleton.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "Component/AnimNextComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineLogs.h"
#include "Entries/AnimNextVariableEntry.h"
#include "GameFramework/Actor.h"
#include "Graph/RigUnit_UAFWriteSystemOutput.h"
#include "Graph/UAFSystemOutputComponent.h"
#include "HAL/IConsoleManager.h"
#include "Module/AnimNextModule.h"
#include "Module/AnimNextModuleFactory.h"
#include "Module/AnimNextModule_EditorData.h"
#include "Module/UAFSystemAssetData.h"
#include "Module/UAFWeakSystemReference.h"
#include "Param/ParamType.h"
#include "RigVMModel/RigVMClient.h"
#include "ReferencePose.h"
#include "RigVMModel/RigVMController.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UAF/AnimNodes/UAFTwoWayBlendNode.h"
#include "UncookedOnlyUtils.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/IAnimNextRigVMVariableInterface.h"
#include "Variables/UAFInputVariableReference.h"
#include "Variables/UAFVariableScope.h"

namespace UE::UAF::Coverage::Eval
{
	using FDesc = TInstancedStruct<UE::UAF::FUAFAnimNodeDesc>;

	// Test objects live only in raw locals, and UWorld::Tick ends with GEngine->ConditionalCollectGarbage.
	// The harness keeps every object it or a test registers alive until ReleaseTestObjects runs in AFTER_EACH.
	inline TArray<TStrongObjectPtr<UObject>>& GetTestObjects()
	{
		static TArray<TStrongObjectPtr<UObject>> TestObjects;
		return TestObjects;
	}

	// Registers InObject so garbage collection keeps it until ReleaseTestObjects, and returns it.
	template<typename ObjectType>
	ObjectType* KeepAlive(ObjectType* InObject)
	{
		if (InObject != nullptr)
		{
			GetTestObjects().Emplace(InObject);
		}
		return InObject;
	}

	// Drops the harness reference to InObject, for tests that prove something else keeps it alive.
	inline void ForgetTestObject(const UObject* InObject)
	{
		GetTestObjects().RemoveAll([InObject](const TStrongObjectPtr<UObject>& InHeld) { return InHeld.Get() == InObject; });
	}

	// Releases every registered object. Call it first in AFTER_EACH.
	inline void ReleaseTestObjects()
	{
		GetTestObjects().Reset();
	}

	// Finds the struct member InName of InStruct and checks that its type is MemberType.
	// Returns nullptr when the member is missing or has another type, so a renamed or retyped property fails the caller's assert
	// instead of being skipped or written through the wrong type.
	template<typename MemberType>
	MemberType* FindStructMember(const UStruct* InStruct, void* InContainer, const TCHAR* InName)
	{
		const FStructProperty* Property = InStruct != nullptr ? FindFProperty<FStructProperty>(InStruct, InName) : nullptr;
		if (Property == nullptr || Property->Struct != TBaseStructure<MemberType>::Get())
		{
			return nullptr;
		}
		return Property->ContainerPtrToValuePtr<MemberType>(InContainer);
	}

	// Finds the TArray<FName> member InName of InStruct. Returns nullptr when it is missing or has another type.
	inline TArray<FName>* FindNameArrayMember(const UStruct* InStruct, void* InContainer, const TCHAR* InName)
	{
		const FArrayProperty* Property = InStruct != nullptr ? FindFProperty<FArrayProperty>(InStruct, InName) : nullptr;
		if (Property == nullptr || CastField<FNameProperty>(Property->Inner) == nullptr)
		{
			return nullptr;
		}
		return Property->ContainerPtrToValuePtr<TArray<FName>>(InContainer);
	}

	// Writes InValue to the object member InName of InStruct.
	// Returns false when the member is missing or InValue's class does not fit the property.
	[[nodiscard]] inline bool SetObjectMember(const UStruct* InStruct, void* InContainer, const TCHAR* InName, UObject* InValue)
	{
		const FObjectPropertyBase* Property = InStruct != nullptr ? FindFProperty<FObjectPropertyBase>(InStruct, InName) : nullptr;
		if (Property == nullptr || (InValue != nullptr && !InValue->IsA(Property->PropertyClass)))
		{
			return false;
		}
		Property->SetObjectPropertyValue_InContainer(InContainer, InValue);
		return true;
	}

	// The Two Way Blend default blend curve maps alpha through Hermite-Cubic.
	inline float HermiteCubic(float InAlpha)
	{
		return InAlpha * InAlpha * (3.0f - 2.0f * InAlpha);
	}

	// Engine content mannequin (has root/pelvis/spine/_l/_r bones) - present in every engine build incl. EngineTest
	inline USkeletalMesh* LoadMannequinMesh()
	{
		return LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP"));
	}

	// Engine stock single-bone mesh used by FUAFAnimNodeEvalCQTests
	inline USkeletalMesh* LoadCubeMesh()
	{
		return LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	}

	// Hand-authored sequences evaluate as the reference pose under the sequencer data model; the legacy model compresses keys
	// (same approach as Engine/Private/Tests/AnimSequenceTrackRootMotionTests.cpp). Hold this while creating + populating a sequence.
	struct FScopedLegacyAnimDataModel
	{
		TArray<UE::Anim::DataModel::IAnimationDataModels*> SuspendedFeatures;

		FScopedLegacyAnimDataModel()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			const FName FeatureName = UE::Anim::DataModel::IAnimationDataModels::GetModularFeatureName();
			SuspendedFeatures = Features.GetModularFeatureImplementations<UE::Anim::DataModel::IAnimationDataModels>(FeatureName);
			for (UE::Anim::DataModel::IAnimationDataModels* Feature : SuspendedFeatures)
			{
				Features.UnregisterModularFeature(FeatureName, Feature);
			}
		}

		FScopedLegacyAnimDataModel(const FScopedLegacyAnimDataModel&) = delete;
		FScopedLegacyAnimDataModel& operator=(const FScopedLegacyAnimDataModel&) = delete;

		~FScopedLegacyAnimDataModel()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			const FName FeatureName = UE::Anim::DataModel::IAnimationDataModels::GetModularFeatureName();
			for (UE::Anim::DataModel::IAnimationDataModels* Feature : SuspendedFeatures)
			{
				Features.RegisterModularFeature(FeatureName, Feature);
			}
		}
	};

	// One keyed bone track: translation/rotation sampled per key by the supplied functions of normalized time [0,1]
	struct FBoneKeySpec
	{
		FName Bone;
		TFunction<FVector(float Alpha)> Translation;
		TFunction<FQuat(float Alpha)> Rotation;
	};

	struct FCurveKeySpec
	{
		FName Curve;
		float StartValue = 0.0f;
		float EndValue = 0.0f;
	};

	// Builds a transient sequence of InNumFrames at InFrameRate fps with the supplied bone tracks (linear keys at every frame)
	inline UAnimSequence* MakeKeyedSequence(TNonNullPtr<USkeleton> InSkeleton, int32 InNumFrames, int32 InFrameRate,
		const TArray<FBoneKeySpec>& InBones, const TArray<FCurveKeySpec>& InCurves = {}, bool bInLoop = true,
		TFunction<void(UAnimSequence*)> InConfigureBeforeCompression = nullptr)
	{
		const FScopedLegacyAnimDataModel ScopedLegacyModel;
		UAnimSequence* Sequence = KeepAlive(NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient));
		Sequence->SetSkeleton(InSkeleton);
		Sequence->bLoop = bInLoop;

		IAnimationDataController& Controller = Sequence->GetController();
		Controller.OpenBracket(NSLOCTEXT("UAFCovA1", "InitSequence", "InitSequence"), false);
		Controller.InitializeModel();
		Controller.SetFrameRate(FFrameRate(InFrameRate, 1), false);
		Controller.SetNumberOfFrames(InNumFrames, false);

		const int32 NumKeys = InNumFrames + 1;
		for (const FBoneKeySpec& Spec : InBones)
		{
			Controller.AddBoneCurve(Spec.Bone, false);
			TArray<FVector> Positions;
			TArray<FQuat> Rotations;
			TArray<FVector> Scales;
			for (int32 Key = 0; Key < NumKeys; ++Key)
			{
				const float Alpha = InNumFrames > 0 ? float(Key) / float(InNumFrames) : 0.0f;
				Positions.Add(Spec.Translation ? Spec.Translation(Alpha) : FVector::ZeroVector);
				Rotations.Add(Spec.Rotation ? Spec.Rotation(Alpha) : FQuat::Identity);
				Scales.Add(FVector::OneVector);
			}
			Controller.SetBoneTrackKeys(Spec.Bone, Positions, Rotations, Scales, false);
		}

		const float Length = float(InNumFrames) / float(InFrameRate);
		for (const FCurveKeySpec& Curve : InCurves)
		{
			const FAnimationCurveIdentifier CurveId(Curve.Curve, ERawCurveTrackTypes::RCT_Float);
			Controller.AddCurve(CurveId, AACF_DefaultCurve, false);
			TArray<FRichCurveKey> Keys;
			Keys.Add(FRichCurveKey(0.0f, Curve.StartValue));
			Keys.Add(FRichCurveKey(Length, Curve.EndValue));
			for (FRichCurveKey& CurveKey : Keys)
			{
				CurveKey.InterpMode = RCIM_Linear;
			}
			Controller.SetCurveKeys(CurveId, Keys, false);
		}
		{
			// The compressed data's DDC key hashes each bone track's key arrays but not the bone the track belongs to
			// (UAnimDataModel::GenerateStateHash), so a root clip and a pelvis clip with identical keys share one DDC entry and the
			// second one plays the first one's bone. A curve named after the keyed bones gives every bone set its own key.
			FString KeyedBones(TEXT("UAFCovKeyedBones"));
			for (const FBoneKeySpec& Spec : InBones)
			{
				KeyedBones += TEXT("_") + Spec.Bone.ToString();
			}
			const FAnimationCurveIdentifier SaltId(FName(*KeyedBones), ERawCurveTrackTypes::RCT_Float);
			Controller.AddCurve(SaltId, AACF_DefaultCurve, false);
			Controller.SetCurveKeys(SaltId, { FRichCurveKey(0.0f, 1.0f), FRichCurveKey(Length, 1.0f) }, false);
		}

		if (InConfigureBeforeCompression)
		{
			// Flags such as bEnableRootMotion feed the compressed data, so they must be set before it is built
			InConfigureBeforeCompression(Sequence);
		}
		Controller.NotifyPopulated();
		Controller.CloseBracket(false);
		Sequence->CacheDerivedDataForCurrentPlatform();
		Sequence->WaitOnExistingCompression();
		// Every keyed clip is evaluated from its compressed data, never from raw keys, so a failed or stale compression must not
		// pass silently. An Error fails the running test every time, where an ensure fires once per session.
		if (!Sequence->IsCompressedDataValid())
		{
			UE_LOGF(LogAnimation, Error, "Keyed sequence %ls has no valid compressed data", *Sequence->GetName());
			return Sequence;
		}
		// A DDC entry shared with another clip holds that clip's data, so sample the middle key back
		const int32 MidKey = NumKeys / 2;
		const float MidAlpha = InNumFrames > 0 ? float(MidKey) / float(InNumFrames) : 0.0f;
		const FAnimExtractContext MidContext(static_cast<double>(MidAlpha * Length));
		const FReferenceSkeleton& RefSkeleton = InSkeleton->GetReferenceSkeleton();
		for (const FBoneKeySpec& Spec : InBones)
		{
			const int32 SkeletonBoneIndex = RefSkeleton.FindBoneIndex(Spec.Bone);
			if (SkeletonBoneIndex == INDEX_NONE)
			{
				UE_LOGF(LogAnimation, Error, "Keyed sequence bone %ls is not in the skeleton", *Spec.Bone.ToString());
				continue;
			}
			FTransform Sampled;
			Sequence->GetBoneTransform(Sampled, FSkeletonPoseBoneIndex(SkeletonBoneIndex), MidContext, false);
			const FVector AuthoredTranslation = Spec.Translation ? Spec.Translation(MidAlpha) : FVector::ZeroVector;
			const FQuat AuthoredRotation = Spec.Rotation ? Spec.Rotation(MidAlpha) : FQuat::Identity;
			const double TranslationError = (Sampled.GetTranslation() - AuthoredTranslation).Size();
			const double RotationErrorDeg = FMath::RadiansToDegrees(Sampled.GetRotation().GetNormalized().AngularDistance(AuthoredRotation.GetNormalized()));
			if (TranslationError > 0.1 || RotationErrorDeg > 0.1)
			{
				UE_LOGF(LogAnimation, Error, "Keyed sequence %ls: compressed %ls at key %d is %ls / %ls, authored %ls / %ls (error %.4f cm, %.4f deg; DDC entry shared with another clip?)",
					*Sequence->GetName(), *Spec.Bone.ToString(), MidKey, *Sampled.GetTranslation().ToString(), *Sampled.GetRotation().Rotator().ToString(),
					*AuthoredTranslation.ToString(), *AuthoredRotation.Rotator().ToString(), TranslationError, RotationErrorDeg);
			}
		}
		return Sequence;
	}

	// Constant pose clip: InBone held at InTranslation / InRotation for the whole clip
	inline UAnimSequence* MakeConstantSequence(TNonNullPtr<USkeleton> InSkeleton, FName InBone, const FVector& InTranslation,
		const FQuat& InRotation = FQuat::Identity, int32 InNumFrames = 30, int32 InFrameRate = 30)
	{
		return MakeKeyedSequence(InSkeleton, InNumFrames, InFrameRate,
			{ FBoneKeySpec{ InBone, [InTranslation](float) { return InTranslation; }, [InRotation](float) { return InRotation; } } });
	}

	// "Time probe" clip: InBone translation X = InUnitsPerSecond * t, so the sampled translation encodes the sampled time
	inline UAnimSequence* MakeTimeProbeSequence(TNonNullPtr<USkeleton> InSkeleton, FName InBone, float InLengthSeconds = 1.0f,
		float InUnitsPerSecond = 100.0f, bool bInLoop = true, int32 InFrameRate = 30)
	{
		const int32 NumFrames = FMath::RoundToInt(InLengthSeconds * InFrameRate);
		const float Length = float(NumFrames) / float(InFrameRate);
		return MakeKeyedSequence(InSkeleton, NumFrames, InFrameRate,
			{ FBoneKeySpec{ InBone, [Length, InUnitsPerSecond](float Alpha) { return FVector(Alpha * Length * InUnitsPerSecond, 0.0, 0.0); }, nullptr } },
			{}, bInLoop);
	}

	inline FDesc MakeSequencePlayer(UAnimSequence* InSequence, EAnimAssetLoopMode InLoopMode = EAnimAssetLoopMode::ForceLoop, float InStartTime = 0.0f)
	{
		FDesc DescStruct;
		DescStruct.InitializeAs<UE::UAF::FUAFSequencePlayerNodeDesc>();
		UE::UAF::FUAFSequencePlayerNodeDesc& Desc = DescStruct.GetMutable<UE::UAF::FUAFSequencePlayerNodeDesc>();
		Desc.Sequence = InSequence;
		Desc.LoopMode = InLoopMode;
		Desc.StartTime = InStartTime;
		return DescStruct;
	}

	// Instantiates a desc whose virtuals are not exported from its module (e.g. Steering, Offset Root Bone, Freeze/Inertial
	// transitions) through its reflected struct, so the owning module constructs it.
	// Returns the typed desc, or nullptr when the struct is missing or does not derive from BaseType.
	template<typename DescType, typename BaseType>
	DescType* InitializeByReflection(TInstancedStruct<BaseType>& OutDesc, const TCHAR* InStructPath)
	{
		const UScriptStruct* Struct = FindObject<UScriptStruct>(nullptr, InStructPath);
		if (Struct == nullptr || !Struct->IsChildOf(TBaseStructure<BaseType>::Get()))
		{
			return nullptr;
		}
		OutDesc.InitializeAsScriptStruct(Struct);
		return &static_cast<DescType&>(OutDesc.GetMutable());
	}

	// Adds a variable to the system and marks it Input scope so the UUAFComponent external API can write it at runtime
	[[nodiscard]] inline bool AddInputVariable(TNonNullPtr<UUAFSystem> InSystem, const FAnimNextParamType& InType, const FString& InName, const FString& InDefault)
	{
		UAnimNextVariableEntry* Entry = UAFTestsUtilities::AddVariable(InSystem, InType, InName, InDefault);
		if (Entry == nullptr)
		{
			return false;
		}
		IUAFRigVMVariableInterface* VariableInterface = Entry;
		return VariableInterface->SetVariableScope(EUAFVariableScope::Input);
	}

	inline FUAFPropertyBinding MakeVariableBinding(const TCHAR* InName, UUAFSystem* InSystem)
	{
		FUAFPropertyBinding Binding;
		Binding.SourceType = EUAFBindingSourceType::Variable;
		Binding.SourceVariable = FAnimNextVariableReference::FromName(InName, InSystem);
		return Binding;
	}

	// Same graph as FUAFAnimNodeEvalCQTests::BuildAnimNodeTestSystem: PrePhysics -> Run Anim Node(desc) -> Write System Output
	[[nodiscard]] inline FString BuildSystem(TFunctionRef<FDesc(UUAFSystem*)> InMakeRootDesc, UUAFSystem*& OutSystem, FName InAttributeSet = NAME_None)
	{
		UUAFSystem* System = Cast<UUAFSystem>(
			UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(GetTransientPackage()), UUAFSystem::StaticClass()));
		if (System == nullptr)
		{
			return TEXT("UUAFSystem creation failed");
		}
		KeepAlive(System);

		UUAFSystem_EditorData* SystemED = Cast<UUAFSystem_EditorData>(UE::UAF::UncookedOnly::FUtils::GetEditorData(System));
		IRigVMClientHost* SystemClientHost = Cast<IRigVMClientHost>(SystemED);
		if (SystemClientHost == nullptr)
		{
			return TEXT("System editor data has no RigVM client host");
		}
		URigVMController* GraphController = UUAFRigVMAssetLibrary::GetControllerByName(System, TEXT("RigVMGraph"));
		if (GraphController == nullptr)
		{
			return TEXT("System has no RigVMGraph controller");
		}
		URigVMGraph* SystemRigVMGraph = GraphController->GetGraph();
		UEdGraph* SystemParentGraph = SystemRigVMGraph ? Cast<UEdGraph>(SystemClientHost->GetEditorObjectForRigVMGraph(SystemRigVMGraph)) : nullptr;
		if (SystemParentGraph == nullptr)
		{
			return TEXT("System RigVMGraph has no editor graph");
		}

		TArray<UEdGraphPin*> FromPins;
		UEdGraphNode* RunAnimNode = UAFTestsUtilities::AddUnitNode(SystemParentGraph,
			FRigUnit_RunAnimNode_v2::StaticStruct()->GetPathName(), FromPins, FVector2f(200.0f, 0.0f));
		if (RunAnimNode == nullptr)
		{
			return TEXT("Run Anim Node creation failed");
		}

		{
			UE::UAF::FUAFAnimNodeDescEx AnimNodeDescEx;
			AnimNodeDescEx.SetBase(InMakeRootDesc(System));
			FString DefaultValue;
			UE::UAF::FUAFAnimNodeDescEx::StaticStruct()->ExportText(DefaultValue, &AnimNodeDescEx, nullptr, nullptr, PPF_None, nullptr);
			URigVMController* SystemController = SystemClientHost->GetController(SystemRigVMGraph);
			if (SystemController == nullptr || !SystemController->SetPinDefaultValue(
				RunAnimNode->GetFName().ToString() + TEXT(".AnimNode"), DefaultValue, true, true, false, false))
			{
				return TEXT("Setting the AnimNode pin default failed");
			}
			if (!InAttributeSet.IsNone() && !SystemController->SetPinDefaultValue(
				RunAnimNode->GetFName().ToString() + TEXT(".AttributeSet"), InAttributeSet.ToString(), true, true, false, false))
			{
				return TEXT("Setting the AttributeSet pin default failed");
			}
		}

		TArray<UEdGraphPin*> WriteFromPins;
		UEdGraphNode* WriteNode = UAFTestsUtilities::AddUnitNode(SystemParentGraph,
			FRigUnit_UAFWriteSystemOutput::StaticStruct()->GetPathName(), WriteFromPins, FVector2f(600.0f, 0.0f));
		if (WriteNode == nullptr)
		{
			return TEXT("Write System Output node creation failed");
		}

		if (!UAFTestsUtilities::AddLink(System,
				TEXT("RigUnit_AnimNextPrePhysicsEvent.ExecuteContext"),
				RunAnimNode->GetFName().ToString() + TEXT(".ExecuteContext"))
			|| !UAFTestsUtilities::AddLink(System,
				RunAnimNode->GetFName().ToString() + TEXT(".ExecuteContext"),
				WriteNode->GetFName().ToString() + TEXT(".ExecuteContext"))
			|| !UAFTestsUtilities::AddLink(System,
				RunAnimNode->GetFName().ToString() + TEXT(".Result"),
				WriteNode->GetFName().ToString() + TEXT(".Value")))
		{
			return TEXT("Graph link creation failed");
		}
		UUAFRigVMAssetLibrary::RecompileVM(System);
		const EAnimNextRigVMAssetState CompilationState = UUAFRigVMAssetLibrary::GetCompilationState(System);
		if (CompilationState != EAnimNextRigVMAssetState::CompiledWithSuccess)
		{
			return FString::Printf(TEXT("System did not compile cleanly (state %d)"), static_cast<int32>(CompilationState));
		}

		OutSystem = System;
		return FString();
	}

	[[nodiscard]] inline FString BuildSystem(const FDesc& InRootDesc, UUAFSystem*& OutSystem)
	{
		return BuildSystem([&InRootDesc](UUAFSystem*) { return InRootDesc; }, OutSystem);
	}

	// Two Way Blend of InA and InB at InAlpha (through the default Hermite-Cubic blend curve), with Sync Phase set to bInSyncPhase.
	inline FDesc MakeTwoWayBlend(const FDesc& InA, const FDesc& InB, float InAlpha, bool bInSyncPhase)
	{
		FDesc DescStruct;
		DescStruct.InitializeAs<UE::UAF::FUAFTwoWayBlendDesc>();
		UE::UAF::FUAFTwoWayBlendDesc& Desc = DescStruct.GetMutable<UE::UAF::FUAFTwoWayBlendDesc>();
		Desc.InputA.SetBase(InA);
		Desc.InputB.SetBase(InB);
		Desc.Alpha = InAlpha;
		Desc.bSyncPhase = bInSyncPhase;
		return DescStruct;
	}

	// Snapshot of one evaluated output pose.
	struct FCoveragePose
	{
		// True only when the pose is written, every LOD bone maps to a bone of the mesh the pose was laid out for, that mesh is the
		// output component's mesh, and the pose serial advanced once for every tick since the runner's previous Read.
		// A System that stops evaluating keeps returning its last retained pose, so a stale snapshot must not count as valid.
		bool bValid = false;
		// True when the pose serial changed since the runner's previous Read.
		bool bFresh = false;
		// Bones by name, each in local space.
		TMap<FName, FTransform> LocalBones;
		// Parent bone of each bone, NAME_None for the root.
		TMap<FName, FName> Parents;
		TMap<FName, float> Curves;
		// Transform attributes such as RootMotionDelta, by attribute name.
		TMap<FName, FTransform> TransformAttributes;
		int32 NumBones = 0;
		uint32 SerialNumber = 0;
		// Serial advance and runner ticks since the previous Read; they match when every tick wrote a pose.
		uint32 SerialAdvance = 0;
		int32 TicksSinceRead = 0;

		bool GetRootMotion(FTransform& OutDelta) const
		{
			if (const FTransform* Found = TransformAttributes.Find(TEXT("RootMotionDelta")))
			{
				OutDelta = *Found;
				return true;
			}
			return false;
		}

		bool GetBone(FName InBone, FTransform& OutTransform) const
		{
			if (const FTransform* Found = LocalBones.Find(InBone))
			{
				OutTransform = *Found;
				return true;
			}
			return false;
		}

		// Composes the component-space transform of InBone from the local pose up the parent chain.
		// Returns false when InBone or any of its ancestors is missing from the snapshot.
		bool ComponentSpace(FName InBone, FTransform& OutTransform) const
		{
			FTransform Result = FTransform::Identity;
			FName Bone = InBone;
			int32 Guard = 0;
			while (!Bone.IsNone())
			{
				const FTransform* Local = LocalBones.Find(Bone);
				const FName* Parent = Parents.Find(Bone);
				if (Local == nullptr || Parent == nullptr || ++Guard > 256)
				{
					return false;
				}
				Result = Result * *Local;
				Bone = *Parent;
			}
			OutTransform = Result;
			return true;
		}

		// Returns FLT_MAX on every axis when InBone is missing, so a missing bone never reads as a plausible translation.
		FVector BoneTranslation(FName InBone) const
		{
			const FTransform* Found = LocalBones.Find(InBone);
			return Found ? Found->GetTranslation() : FVector(TNumericLimits<float>::Max());
		}

		// Returns the zero quaternion when InBone is missing.
		// Normalizing it gives Identity, so callers that normalize must check GetBone first.
		FQuat BoneRotation(FName InBone) const
		{
			const FTransform* Found = LocalBones.Find(InBone);
			return Found ? Found->GetRotation() : FQuat(0, 0, 0, 0);
		}

		// Max translation (cm) and rotation (deg) difference over the bones both snapshots share.
		// OutComparedBones counts the shared bones, so callers can assert that the comparison covered every bone.
		void MaxDelta(const FCoveragePose& InOther, double& OutMaxTranslation, double& OutMaxRotationDeg, bool& bOutAnyNaN, int32& OutComparedBones) const
		{
			OutMaxTranslation = 0.0;
			OutMaxRotationDeg = 0.0;
			bOutAnyNaN = false;
			OutComparedBones = 0;
			for (const TPair<FName, FTransform>& Pair : LocalBones)
			{
				const FTransform* Other = InOther.LocalBones.Find(Pair.Key);
				if (Other == nullptr)
				{
					continue;
				}
				++OutComparedBones;
				if (Pair.Value.ContainsNaN() || Other->ContainsNaN())
				{
					bOutAnyNaN = true;
					continue;
				}
				OutMaxTranslation = FMath::Max(OutMaxTranslation, (Pair.Value.GetTranslation() - Other->GetTranslation()).Size());
				// Stored reference rotations are not exactly unit length, and AngularDistance reports spurious tenths of a degree on them.
				OutMaxRotationDeg = FMath::Max(OutMaxRotationDeg, FMath::RadiansToDegrees(Pair.Value.GetRotation().GetNormalized().AngularDistance(Other->GetRotation().GetNormalized())));
			}
		}
	};

	// Runs a UUAFSystem on a real UUAFComponent in a transient game world with fixed delta time ticks.
	struct FCoverageRunner
	{
		UWorld* World = nullptr;
		AActor* Actor = nullptr;
		USkeletalMeshComponent* MeshComponent = nullptr;
		UUAFComponent* UAFComponent = nullptr;

		FCoverageRunner() = default;
		FCoverageRunner(const FCoverageRunner&) = delete;
		FCoverageRunner& operator=(const FCoverageRunner&) = delete;

		~FCoverageRunner()
		{
			Shutdown();
		}

		[[nodiscard]] FString Start(TNonNullPtr<UUAFSystem> InSystem, TNonNullPtr<USkeletalMesh> InMesh)
		{
			// GamePreview keeps the tests independent of the host project.
			// It is a game world (IsGameWorld), so UAF runs its runtime path; UAF only special-cases Editor and EditorPreview.
			// The default UWorldSubsystem::DoesSupportWorldType excludes it, so the project's world subsystems (Mass, AI, and so on)
			// are not created and cannot log into, or tick alongside, the System under test.
			World = UWorld::CreateWorld(EWorldType::GamePreview, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("UAFCovEvalWorld")));
			if (World == nullptr)
			{
				return TEXT("World creation failed");
			}
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::GamePreview);
			WorldContext.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
			World->BeginPlay();

			Actor = World->SpawnActor<AActor>();
			if (Actor == nullptr)
			{
				return TEXT("Actor spawn failed");
			}

			MeshComponent = NewObject<USkeletalMeshComponent>(Actor);
			MeshComponent->SetSkeletalMeshAsset(InMesh);
			// UAF writes the pose, and an anim-BP-driven component rejects the write.
			MeshComponent->bEnableAnimation = false;
			Actor->SetRootComponent(MeshComponent);
			Actor->AddInstanceComponent(MeshComponent);
			MeshComponent->RegisterComponent();

			UAFComponent = NewObject<UUAFComponent>(Actor);
			UAFComponent->SetAsset(TInstancedStruct<FUAFSystemFactoryAsset>::Make<FUAFSystemFactoryAsset_System>(InSystem.Get()));
			Actor->AddInstanceComponent(UAFComponent);
			UAFComponent->RegisterComponent();
			static_cast<UActorComponent*>(UAFComponent)->Activate(true);

			if (!UAFComponent->GetSystemReference().IsValid())
			{
				return TEXT("UUAFComponent did not allocate a system");
			}
			return FString();
		}

		void Tick(float InDeltaTime, int32 InCount = 1)
		{
			for (int32 Index = 0; Index < InCount; ++Index)
			{
				// A tick function runs at most once per GFrameCounter value.
				// Several world ticks inside one engine frame must advance GFrameCounter, or only the first tick reaches the System.
				++GFrameCounter;
				World->Tick(LEVELTICK_All, InDeltaTime);
				++TicksSinceRead;
			}
		}

		// Moves the mesh component, as a character's capsule moves when it consumes root motion.
		// UUAFComponent pushes the new transform to the System, and warping nodes read it as the mesh transform on the next update.
		bool SetMeshTransform(const FTransform& InTransform)
		{
			if (MeshComponent == nullptr)
			{
				return false;
			}
			MeshComponent->SetWorldTransform(InTransform);
			return true;
		}

		template<typename ValueType>
		bool SetInput(const TCHAR* InName, TNonNullPtr<UUAFSystem> InSystem, const ValueType& InValue)
		{
			return UAFComponent->SetVariable(FUAFInputVariableReference::FromName(InName, InSystem), InValue);
		}

		// Snapshots the retained output pose.
		// Each call consumes the serial and the tick count, so a second Read with no tick between them is stale.
		FCoveragePose Read()
		{
			FCoveragePose Snapshot;
			Snapshot.TicksSinceRead = TicksSinceRead;
			TicksSinceRead = 0;
			if (UAFComponent == nullptr)
			{
				return Snapshot;
			}
			bool bReadPose = false;
			UAFComponent->GetSystemReference().ReadComponent<FUAFSystemOutputComponent>(
				[&Snapshot, &bReadPose](TConstStructView<FUAFSystemOutputComponent> InView)
				{
					const FAnimNextGraphLODPose& Pose = InView.Get().GetCurrentPose();
					Snapshot.SerialNumber = InView.Get().GetCurrentPoseSerialNumber();
					bReadPose = true;
					const UE::UAF::FLODPoseHeap& LODPose = Pose.LODPose;
					if (!LODPose.IsValid() || LODPose.RefPose == nullptr)
					{
						return;
					}
					// Bone indices come from the ref pose the pose was laid out for, and after a failed remap that ref pose can still
					// belong to the previous mesh, so name bones through it and reject a pose laid out for another mesh.
					const USkeletalMesh* PoseMesh = LODPose.RefPose->GetSkeletalMeshAsset();
					if (PoseMesh == nullptr || PoseMesh != InView.Get().GetSkeletalMesh())
					{
						return;
					}
					const FReferenceSkeleton& RefSkeleton = PoseMesh->GetRefSkeleton();
					const TArrayView<const FBoneIndexType> LODToMesh = LODPose.GetLODBoneIndexToMeshBoneIndexMap();
					const int32 NumBones = LODPose.LocalTransformsView.Num();
					Snapshot.NumBones = NumBones;
					for (int32 LODBoneIndex = 0; LODBoneIndex < NumBones && LODBoneIndex < LODToMesh.Num(); ++LODBoneIndex)
					{
						const int32 MeshBoneIndex = LODToMesh[LODBoneIndex];
						if (RefSkeleton.IsValidIndex(MeshBoneIndex))
						{
							const FTransform Local = LODPose.LocalTransformsView[LODBoneIndex];
							Snapshot.LocalBones.Add(RefSkeleton.GetBoneName(MeshBoneIndex), Local);
							const int32 ParentIndex = RefSkeleton.GetParentIndex(MeshBoneIndex);
							Snapshot.Parents.Add(RefSkeleton.GetBoneName(MeshBoneIndex), ParentIndex != INDEX_NONE ? RefSkeleton.GetBoneName(ParentIndex) : NAME_None);
						}
					}
					Pose.Curves.ForEachElement([&Snapshot](const UE::Anim::FCurveElement& InElement)
					{
						Snapshot.Curves.Add(InElement.Name, InElement.Value);
					});
					const int32 TransformTypeIndex = Pose.Attributes.FindTypeIndex(FTransformAnimationAttribute::StaticStruct());
					if (TransformTypeIndex != INDEX_NONE)
					{
						const TConstArrayView<UE::Anim::FAttributeId> Keys = Pose.Attributes.GetIdentifiers(TransformTypeIndex);
						const TConstArrayView<UE::Anim::FAttributeReference> Values = Pose.Attributes.GetValuesView(TransformTypeIndex);
						for (int32 Index = 0; Index < Keys.Num() && Index < Values.Num(); ++Index)
						{
							if (const FTransformAnimationAttribute* Attribute = Values[Index].template GetPtr<FTransformAnimationAttribute>())
							{
								Snapshot.TransformAttributes.Add(Keys[Index].GetName(), Attribute->Value);
							}
						}
					}
					Snapshot.bValid = NumBones > 0 && Snapshot.LocalBones.Num() == NumBones;
				});
			if (!bReadPose)
			{
				return Snapshot;
			}
			// Unsigned subtraction keeps the advance correct across a serial wrap.
			Snapshot.SerialAdvance = Snapshot.SerialNumber - LastReadSerial;
			Snapshot.bFresh = Snapshot.SerialAdvance != 0;
			Snapshot.bValid = Snapshot.bValid && Snapshot.bFresh && Snapshot.SerialAdvance == static_cast<uint32>(Snapshot.TicksSinceRead);
			LastReadSerial = Snapshot.SerialNumber;
			return Snapshot;
		}

		void Shutdown()
		{
			if (UAFComponent)
			{
				UAFComponent->UnregisterComponent();
				UAFComponent = nullptr;
			}
			if (MeshComponent)
			{
				MeshComponent->UnregisterComponent();
				MeshComponent = nullptr;
			}
			Actor = nullptr;
			if (World)
			{
				// Destroy the world first, so its simulation actors are removed while the world still has a context.
				World->DestroyWorld(false);
				GEngine->DestroyWorldContext(World);
				World = nullptr;
			}
		}

	private:
		// CurrentPoseSerialNumber starts at 0 and advances once per anim tick that wrote output.
		uint32 LastReadSerial = 0;
		int32 TicksSinceRead = 0;
	};

	// Overrides a console variable until the end of the scope, then restores its previous string value.
	// Writes at the current priority, as FTestConsoleVariable does, so the restore does not leave the CVar raised to SetByCode.
	struct FScopedCVar
	{
		IConsoleVariable* Variable = nullptr;
		FString Previous;

		FScopedCVar(const TCHAR* InName, const FString& InValue)
		{
			Variable = IConsoleManager::Get().FindConsoleVariable(InName);
			if (Variable)
			{
				Previous = Variable->GetString();
				Variable->SetWithCurrentPriority(*InValue);
			}
		}
		FScopedCVar(const FScopedCVar&) = delete;
		FScopedCVar& operator=(const FScopedCVar&) = delete;
		~FScopedCVar()
		{
			if (Variable)
			{
				Variable->SetWithCurrentPriority(*Previous);
			}
		}
		bool IsValid() const
		{
			return Variable != nullptr;
		}
	};

	// Builds the System, runs InTicks ticks of InDeltaTime and snapshots the pose.
	// Returns an error string, or an empty string when every tick wrote a fresh pose.
	[[nodiscard]] inline FString EvaluateDesc(TFunctionRef<FDesc(UUAFSystem*)> InMakeRootDesc, TNonNullPtr<USkeletalMesh> InMesh, float InDeltaTime, int32 InTicks, FCoveragePose& OutSnapshot)
	{
		UUAFSystem* System = nullptr;
		FString Error = BuildSystem(InMakeRootDesc, System);
		if (!Error.IsEmpty())
		{
			return Error;
		}
		FCoverageRunner Runner;
		Error = Runner.Start(System, InMesh);
		if (!Error.IsEmpty())
		{
			return Error;
		}
		Runner.Tick(InDeltaTime, InTicks);
		OutSnapshot = Runner.Read();
		if (OutSnapshot.SerialAdvance != static_cast<uint32>(InTicks))
		{
			return FString::Printf(TEXT("Pose serial advanced %u of %d ticks (System stalled)"), OutSnapshot.SerialAdvance, InTicks);
		}
		return OutSnapshot.bValid ? FString() : FString(TEXT("Output pose was not written for the output component's mesh"));
	}

	[[nodiscard]] inline FString EvaluateDesc(const FDesc& InDesc, TNonNullPtr<USkeletalMesh> InMesh, float InDeltaTime, int32 InTicks, FCoveragePose& OutSnapshot)
	{
		return EvaluateDesc([&InDesc](UUAFSystem*) { return InDesc; }, InMesh, InDeltaTime, InTicks, OutSnapshot);
	}
}

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
