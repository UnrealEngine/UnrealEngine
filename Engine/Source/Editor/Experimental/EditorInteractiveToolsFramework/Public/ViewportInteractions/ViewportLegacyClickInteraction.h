// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ViewportClickInteraction.h"
#include "UObject/Object.h"
#include "ViewportLegacyClickInteraction.generated.h"

#define UE_API EDITORINTERACTIVETOOLSFRAMEWORK_API

/**
 * An interaction that passes through ITF clicks through to the legacy viewport click handlers.
 */
UCLASS(MinimalAPI)
class UViewportLegacyClickInteraction : public UViewportClickInteraction
{
	GENERATED_BODY()
	
public:
	UViewportLegacyClickInteraction();	

protected:

	virtual void BuildBehaviors() override;
	
	virtual void ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View) override;
};

#undef UE_API
