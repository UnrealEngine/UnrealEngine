// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RL5AnimInstance.h"

#include "Animation/AnimSequenceBase.h"
#include "Animation/AnimationAsset.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "RL5PreviewUserData.h"
#include "RL5StreamedImage.h"
#include "Templates/Casts.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RL5AnimInstance)

void FRL5ControlSource::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	const double Length = Animation != nullptr ? Animation->GetPlayLength() : 0.0;
	Time = Length > 0.0 ? FMath::Fmod(Time + Context.GetDeltaTime(), Length) : 0.0;
}

void FRL5ControlSource::Evaluate_AnyThread(FPoseContext& Output)
{
	Output.ResetToRefPose();
	if (Animation != nullptr)
	{
		Animation->EvaluateCurveData(Output.Curve, FAnimExtractContext(Time));
	}
	Output.Curve.Combine(Controls);
}

void FRL5AnimInstanceProxy::Initialize(UAnimInstance* InAnimInstance)
{
	// Linked before the base reads the root node: the proxy is at its final address by now.
	Node.Source.SetLinkNode(&ControlSource);
	FAnimInstanceProxy::Initialize(InAnimInstance);
}

void FRL5AnimInstanceProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);

	URL5AnimInstance* Instance = CastChecked<URL5AnimInstance>(InAnimInstance);
	const USkeletalMeshComponent* Component = Instance->GetSkelMeshComponent();
	USkeletalMesh* Mesh = Component != nullptr ? Component->GetSkeletalMeshAsset() : nullptr;
	const URL5PreviewUserData* Preview = Mesh != nullptr ? Mesh->GetAssetUserData<URL5PreviewUserData>() : nullptr;

	Instance->Animation = Preview != nullptr ? Preview->Animation.Get() : nullptr;
	ControlSource.Animation = Instance->Animation.Get();

	// The mesh's values, then the instance's over them; copied only when one of them changed.
	const TMap<FName, float>* Sources[2] = {Preview != nullptr ? &Preview->Controls : nullptr, &Instance->Controls};
	uint32 Hash = 0;
	for (const TMap<FName, float>* Source : Sources)
	{
		if (Source != nullptr)
		{
			for (const TPair<FName, float>& Control : *Source)
			{
				Hash = HashCombine(Hash, HashCombine(GetTypeHash(Control.Key), GetTypeHash(Control.Value)));
			}
			Hash = HashCombine(Hash, GetTypeHash(Source->Num()));
		}
	}
	if (Hash != ControlsHash)
	{
		ControlsHash = Hash;
		FBlendedHeapCurve& Curve = ControlSource.Controls;
		Curve.Empty();
		for (const TMap<FName, float>* Source : Sources)
		{
			if (Source != nullptr)
			{
				for (const TPair<FName, float>& Control : *Source)
				{
					Curve.Set(Control.Key, Control.Value);
				}
			}
		}
		// Sorted here, not by the first Combine on a worker thread.
		Curve.HasElement(NAME_None);
	}
}

FAnimNode_Base* FRL5AnimInstanceProxy::GetCustomRootNode()
{
	return &Node;
}

void FRL5AnimInstanceProxy::GetCustomNodes(TArray<FAnimNode_Base*>& OutNodes)
{
	OutNodes.Add(&Node);
}

void URL5AnimInstance::SetControl(FName Curve, float Value)
{
	Controls.Add(Curve, Value);
}

float URL5AnimInstance::GetControl(FName Curve) const
{
	const float* Value = Controls.Find(Curve);
	return Value != nullptr ? *Value : 0.0f;
}

void URL5AnimInstance::ResetControls()
{
	Controls.Reset();
}

const FRL5RigInstance* URL5AnimInstance::GetRigInstance() const
{
	return FRL5SharedRigsTestSeam::GetRigInstance(GetProxyOnGameThread<FRL5AnimInstanceProxy>().Node);
}

bool URL5AnimInstance::SetStreamingState(const FRL5MeshStreamingState* State)
{
	return FRL5SharedRigsTestSeam().SetStreamingState(GetProxyOnGameThread<FRL5AnimInstanceProxy>().Node, State != nullptr ? TOptional<FRL5MeshStreamingState>(*State) : TOptional<FRL5MeshStreamingState>());
}

FAnimInstanceProxy* URL5AnimInstance::CreateAnimInstanceProxy()
{
	return new FRL5AnimInstanceProxy(this);
}
