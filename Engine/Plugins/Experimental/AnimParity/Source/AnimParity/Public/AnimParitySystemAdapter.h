// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimParityTypes.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/Object.h"

#include "AnimParitySystemAdapter.generated.h"

/**
 * Runs one animation system on a skeletal mesh for a comparison.
 * Subclass it to compare other systems. The API is experimental and can change.
 */
UCLASS(MinimalAPI, Abstract, Experimental, EditInlineNew, DefaultToInstanced, CollapseCategories)
class UAnimParitySystemAdapter : public UObject
{
	GENERATED_BODY()

public:
	/** Starts the system on InContext.Mesh, free of gameplay side effects on the shadow mesh. Returns whether it started. */
	virtual bool Setup(const FAnimParitySetupContext& InContext) PURE_VIRTUAL(UAnimParitySystemAdapter::Setup, return false;);

	/** Undoes what Setup changed on the owning actor. */
	ANIMPARITY_API virtual void Teardown();

	/** The object running the system, such as its anim instance or UAF component. A new one means the system restarted. */
	virtual const UObject* GetInstance() const PURE_VIRTUAL(UAnimParitySystemAdapter::GetInstance, return nullptr;);
};
