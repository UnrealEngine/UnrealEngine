// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeGraphAnimModifier.h"
#include "RelativeBodyBakeUtils.h"

#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Logging/MessageLog.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "RelativeBodyAnimNotifies.h"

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
	FRelativeBodyBakeUtils::BuildBakeData(BakeData, SkeletalMeshAsset, PhysicsAsset, InAnimation, TrackingBodyNames, EffectorBodyNames, PropsData, bPropsFloorInfoBaking);

	// Unlike the legacy props modifier, invalid props don't bail the whole bake -- they just mean
	// no prop-body edges got added; the body-body bake is unaffected and still worth writing.
	if (!PropsData.IsEmpty() && BakeData.AttributeGraph.Edges.Num() <= BakeData.BodyEdgeCount)
	{
		FMessageLog(RelativeBodyBakeLogName).Warning(LOCTEXT("GraphBake.PropsInvalid", "RelativeGraphAnimModifier: PropsData was configured but every prop failed to translate; no prop-body edges baked."));
	}

	FBakeSampleData SampleData;
	FRelativeBodyBakeUtils::SampleFramePairVerts(SampleData, BakeData, SampleRate, DistanceThreshold);

	FName TrackName("RelGraph-<" + SkeletalMeshAsset->GetName() + ">");
	if (!UAnimationBlueprintLibrary::IsValidAnimNotifyTrackName(InAnimation, TrackName))
	{
		UAnimationBlueprintLibrary::AddAnimationNotifyTrack(InAnimation, TrackName, FLinearColor::MakeRandomColor());
		GeneratedNotifyTracks.Add(TrackName);
	}
	
	// TODO: Move this to AssetUserData instead, slightly simplifies read and probably removes notify annoyance we don't need
	UAnimNotify* Notify = UAnimationBlueprintLibrary::AddAnimationNotifyEvent(InAnimation, TrackName, 0., URelativeGraphBakeAnimNotify::StaticClass());
	if (URelativeGraphBakeAnimNotify* GraphNotify = Cast<URelativeGraphBakeAnimNotify>(Notify))
	{
		FRelativeBodyBakeUtils::WriteGraphNotify(GraphNotify, BakeData, SampleData);
	}
}

void URelativeGraphAnimModifier::OnRevert_Implementation(UAnimSequence* InAnimation)
{
	for (const FName& TrackName : GeneratedNotifyTracks)
	{
		UAnimationBlueprintLibrary::RemoveAnimationNotifyTrack(InAnimation, TrackName);
	}
	GeneratedNotifyTracks.Reset();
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
