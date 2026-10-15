// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeGraphAnimModifier.h"
#include "RelativeBodyBakeUtils.h"

#include "RelativeBodyAnimNotifies.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Logging/MessageLog.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Animation/AnimData/AttributeIdentifier.h"

#define LOCTEXT_NAMESPACE "RelativeGraphAnimModifier"

void URelativeGraphAnimModifier::OnApply_Implementation(UAnimSequence* InAnimation)
{
	if (!InAnimation)
	{
		FMessageLog(RelativeBodyBakeLogName).Error(LOCTEXT("GraphBake.InvalidAnim", "Cannot create RelativeGraphAnimNotify. Reason: Invalid Animation"));
		return;
	}
	if (!SkeletalMeshAsset)
	{
		FMessageLog(RelativeBodyBakeLogName).Error(LOCTEXT("GraphBake.InvalidSkelMesh", "Cannot create RelativeGraphAnimNotify. Reason: Invalid SkeletalMeshComponent"));
		return;
	}
	if (!PhysicsAssetOverride)
	{
		FMessageLog(RelativeBodyBakeLogName).Warning(LOCTEXT("GraphBake.NoPhysAssetOverride", "RelativeGraphAnimModifier: No physics asset override specified, using skeletal mesh physics asset!"));
	}

	UPhysicsAsset* PhysicsAsset = GetPhysicsAsset();
	if (!PhysicsAsset)
	{
		FMessageLog(RelativeBodyBakeLogName).Error(LOCTEXT("GraphBake.InvalidPhysAsset", "Cannot create RelativeGraphAnimNotify. Reason: Must specify valid physics asset"));
		return;
	}

	FBakeData BakeData;
	FRelativeBodyBakeUtils::BuildBakeData(BakeData, 
		SkeletalMeshAsset,
		PhysicsAsset,
		InAnimation,
		TrackingBodyNames,
		EffectorBodyNames,
		PropsData,
		PropPropEdges,
		BodyFloorPelvisAnchors,
		bPropsFloorInfoBaking,
		bBodyFloorBaking,
		bEffectorFloorBaking);

	// Unlike the legacy props modifier, invalid props don't bail the whole bake -- they just mean
	// no prop-body edges got added; the body-body bake is unaffected and still worth writing.
	if (!PropsData.IsEmpty() && BakeData.AttributeGraph.Edges.Num() <= BakeData.BodyEdgeCount)
	{
		FMessageLog(RelativeBodyBakeLogName).Warning(LOCTEXT("GraphBake.PropsInvalid", "RelativeGraphAnimModifier: PropsData was configured but every prop failed to translate; no prop-body edges baked."));
	}

	const float LargeDistThresh = 500.0f;
	FBakeSampleData SampleData;
	FRelativeBodyBakeUtils::SampleFramePairVerts(SampleData, BakeData, SampleRate, LargeDistThresh);
	
	FBakeSampleData SmoothedSampleData;
	FRelativeBodyBakeUtils::TemporalSmoothFrameSamples(SmoothedSampleData, SampleData, TemporalSmoothingRadius);
	if (SmoothedSampleData.PairSamples.IsEmpty())
	{
		return;
	}
	
	// TODO: Possibly set this to crc32, but maybe also just use passed-in montage data (avoids reset across internal sequences)
	// Make (stable) UID from anim seq path/name
	const uint32 SeqUID = GetTypeHash(InAnimation->GetPathName());
	BakeData.AttributeGraph.UID = SeqUID;
	
	// Write anim attributes
	FName RootBoneName = SkeletalMeshAsset->GetRefSkeleton().GetBoneName(0);
	IAnimationDataController& Controller = InAnimation->GetController();
	
	if (!bBakeOldGraphNotify)
	{
		FAnimationAttributeIdentifier GraphAttribId = UAnimationAttributeIdentifierExtensions::CreateAttributeIdentifier(
			InAnimation, FRelativeBodyGraphData::GetAttributeName(), RootBoneName, FRelativeBodyGraphData::StaticStruct());
	
		FAnimationAttributeIdentifier FramesAttribId = UAnimationAttributeIdentifierExtensions::CreateAttributeIdentifier(
			InAnimation, FRelativeBodyFrameData::GetAttributeName(), RootBoneName, FRelativeBodyFrameData::StaticStruct());
	
		Controller.AddAttribute(GraphAttribId);
		Controller.SetTypedAttributeKey<FRelativeBodyGraphData>(GraphAttribId, 0.0f, BakeData.AttributeGraph);
	
		Controller.AddAttribute(FramesAttribId);
		Controller.SetTypedAttributeKeys<FRelativeBodyFrameData>(FramesAttribId, SmoothedSampleData.SampleTimes, SmoothedSampleData.PairSamples);
	
		GeneratedAttributes.Add(GraphAttribId);
		GeneratedAttributes.Add(FramesAttribId);
	}
	else
	{
		// Write graph notify
		FName TrackName("RelGraph-<" + SkeletalMeshAsset->GetName() + ">");
		if (!UAnimationBlueprintLibrary::IsValidAnimNotifyTrackName(InAnimation, TrackName))
		{
			UAnimationBlueprintLibrary::AddAnimationNotifyTrack(InAnimation, TrackName, FLinearColor::MakeRandomColor());
		}
	
		// TODO: Move this to AssetUserData instead, slightly simplifies read and probably removes notify annoyance we don't need
		UAnimNotify* Notify = UAnimationBlueprintLibrary::AddAnimationNotifyEvent(InAnimation, TrackName, 0., URelativeGraphBakeAnimNotify::StaticClass());
		if (URelativeGraphBakeAnimNotify* GraphNotify = Cast<URelativeGraphBakeAnimNotify>(Notify))
		{
			FRelativeBodyBakeUtils::WriteGraphNotify(GraphNotify, BakeData, SmoothedSampleData);
		}
	}
}

void URelativeGraphAnimModifier::OnRevert_Implementation(UAnimSequence* InAnimation)
{
	// Remove graph notify
	if (IsValid(SkeletalMeshAsset))
	{
		// TODO: Remove once we think it's not necessary
		FName TrackName("RelGraph-<" + SkeletalMeshAsset->GetName() + ">");
		UAnimationBlueprintLibrary::RemoveAnimationNotifyTrack(InAnimation, TrackName);
	}
	
	// Remove generated attributes
	IAnimationDataModel* Model = InAnimation->GetDataModel();
	IAnimationDataController& Controller = InAnimation->GetController();
	for (const FAnimationAttributeIdentifier& AttribId : GeneratedAttributes)
	{
		if (Model->FindAttribute(AttribId))
		{
			Controller.RemoveAttribute(AttribId);
		}
	}
	
	GeneratedAttributes.Reset();
}

UPhysicsAsset* URelativeGraphAnimModifier::GetPhysicsAsset() const
{
	if (PhysicsAssetOverride)
		return PhysicsAssetOverride;
	if (SkeletalMeshAsset)
		return SkeletalMeshAsset->GetPhysicsAsset();
	return nullptr;
}

#undef LOCTEXT_NAMESPACE
