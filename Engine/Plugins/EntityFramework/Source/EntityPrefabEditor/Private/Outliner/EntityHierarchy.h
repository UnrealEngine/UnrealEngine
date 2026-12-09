// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorHierarchy.h"

class FEntityHierarchy : public FActorHierarchy
{
public:
	static TUniquePtr<FEntityHierarchy> Create(ISceneOutlinerMode* Mode, const TWeakObjectPtr<UWorld>& World);
	virtual ~FEntityHierarchy() override;

protected:
	using FActorHierarchy::FActorHierarchy;

	virtual FSceneOutlinerTreeItemPtr CreateItemForActor(AActor* InActor, bool bForce = false) const override;

	virtual void OnObjectsReplaced(const FCoreUObjectDelegates::FReplacementObjectMap& ReplacedObjects);
	virtual void OnObjectsReinstanced(const FCoreUObjectDelegates::FReplacementObjectMap& ReplacedObjects);
};
