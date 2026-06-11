// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ActorEntityBridge.h"
#include "TagComponent.h" // IWYU pragma: keep

class AActor;

class FTagComponentBridge : public TActorEntityBridge<verse::tag_component>
{

public:
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;

private:
	TWeakObjectPtr<AActor> Actor;
	TWeakObjectPtr<verse::tag_component> TagComponent;
};
