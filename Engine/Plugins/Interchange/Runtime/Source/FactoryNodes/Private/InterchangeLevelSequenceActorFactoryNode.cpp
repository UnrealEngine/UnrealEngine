// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeLevelSequenceActorFactoryNode.h"

#if WITH_ENGINE
#include "LevelSequenceActor.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeLevelSequenceActorFactoryNode)

UClass* UInterchangeLevelSequenceActorFactoryNode::GetObjectClass() const
{
#if WITH_ENGINE
	return ALevelSequenceActor::StaticClass();
#else
	return nullptr;
#endif
}

bool UInterchangeLevelSequenceActorFactoryNode::GetCustomLevelSequenceFactoryNodeUid(FString& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(LevelSequenceFactoryNodeUid, FString);
}

bool UInterchangeLevelSequenceActorFactoryNode::SetCustomLevelSequenceFactoryNodeUid(const FString& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(LevelSequenceFactoryNodeUid, FString);
}

bool UInterchangeLevelSequenceActorFactoryNode::GetCustomAutoPlay(bool& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(AutoPlay, bool);
}

bool UInterchangeLevelSequenceActorFactoryNode::SetCustomAutoPlay(const bool& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(AutoPlay, bool);
}
