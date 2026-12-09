// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeLevelSequenceFactoryNode.h"

#include "LevelSequence.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeLevelSequenceFactoryNode)

UInterchangeLevelSequenceFactoryNode::UInterchangeLevelSequenceFactoryNode()
{
	CustomAnimationTrackUids.Initialize(Attributes, TEXT("AnimationTrackUids"));
	BindableActors.Initialize(Attributes, TEXT("BindableActors"));
}

UClass* UInterchangeLevelSequenceFactoryNode::GetObjectClass() const
{
	return ULevelSequence::StaticClass();
}

int32 UInterchangeLevelSequenceFactoryNode::GetCustomAnimationTrackUidCount() const
{
	return CustomAnimationTrackUids.GetCount();
}

void UInterchangeLevelSequenceFactoryNode::GetCustomAnimationTrackUids(TArray<FString>& OutAnimationTrackUids) const
{
	CustomAnimationTrackUids.GetItems(OutAnimationTrackUids);
}

void UInterchangeLevelSequenceFactoryNode::GetCustomAnimationTrackUid(const int32 Index, FString& OutAnimationTrackUid) const
{
	CustomAnimationTrackUids.GetItem(Index, OutAnimationTrackUid);
}

bool UInterchangeLevelSequenceFactoryNode::AddCustomAnimationTrackUid(const FString& AnimationTrackUid)
{
	return CustomAnimationTrackUids.AddItem(AnimationTrackUid);
}

bool UInterchangeLevelSequenceFactoryNode::RemoveCustomAnimationTrackUid(const FString& AnimationTrackUid)
{
	return CustomAnimationTrackUids.RemoveItem(AnimationTrackUid);
}

bool UInterchangeLevelSequenceFactoryNode::GetCustomFrameRate(float& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(FrameRate, float);
}

bool UInterchangeLevelSequenceFactoryNode::SetCustomFrameRate(const float& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(FrameRate, float);
}

bool UInterchangeLevelSequenceFactoryNode::SetTargetLevelSequence(const FSoftObjectPath& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(TargetLevelSequence, FSoftObjectPath);
}

bool UInterchangeLevelSequenceFactoryNode::GetTargetLevelSequence(FSoftObjectPath& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(TargetLevelSequence, FSoftObjectPath);
}

bool UInterchangeLevelSequenceFactoryNode::SetTrackCollisionHandling(const EInterchangeLevelSequenceTrackCollision& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(TrackCollisionHandling, EInterchangeLevelSequenceTrackCollision);
}

bool UInterchangeLevelSequenceFactoryNode::GetTrackCollisionHandling(EInterchangeLevelSequenceTrackCollision& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(TrackCollisionHandling, EInterchangeLevelSequenceTrackCollision);
}

bool UInterchangeLevelSequenceFactoryNode::SetAllowCreatingBindings(const bool& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(AllowCreatingBindings, bool);
}

bool UInterchangeLevelSequenceFactoryNode::GetAllowCreatingBindings(bool& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(AllowCreatingBindings, bool);
}

bool UInterchangeLevelSequenceFactoryNode::SetAllowCreatingTracks(const bool& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(AllowCreatingTracks, bool);
}

bool UInterchangeLevelSequenceFactoryNode::GetAllowCreatingTracks(bool& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(AllowCreatingTracks, bool);
}

bool UInterchangeLevelSequenceFactoryNode::AddBindableActor(const FString& ActorObjectPath)
{
	return BindableActors.AddItem(ActorObjectPath);
}

void UInterchangeLevelSequenceFactoryNode::GetBindableActors(TArray<FString>& OutActorObjectPaths) const
{
	BindableActors.GetItems(OutActorObjectPaths);
}
