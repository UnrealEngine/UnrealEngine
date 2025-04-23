// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLiveLinkSourceActorFactory.h"
#include "MetaHumanLiveLinkSourceActor.h"

#define LOCTEXT_NAMESPACE "MetaHumanLiveLinkSourceActorFactory"



UMetaHumanLiveLinkSourceActorFactory::UMetaHumanLiveLinkSourceActorFactory(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
{
	DisplayName = LOCTEXT("MetaHumanLiveLinkSourceActorDisplayName", "MetaHuman Live Link Source");

	NewActorClass = AMetaHumanLiveLinkSourceActor::StaticClass();
}

#undef LOCTEXT_NAMESPACE
