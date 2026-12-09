// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorEntityBridge.h"
#include "TagComponent.h"

class AActor;

class FTagComponentBridge : public TActorEntityBridge<verse::tag_component>
{

public:
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;

private:
	TWeakObjectPtr<AActor> Actor;
	TWeakObjectPtr<verse::tag_component> TagComponent;
};
