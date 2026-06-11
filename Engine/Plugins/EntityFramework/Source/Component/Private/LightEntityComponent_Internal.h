// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/World.h"
#include "LightEntityComponent.h"

class UWorld;

namespace LightEntityComponentInternal
{
	/** Helper to create instance of derived proxy light actor class */
	template <typename TLightProxyClass>
	TLightProxyClass* SpawnDerivedLightProxyActor(TNotNull<UWorld*> World)
	{
		static_assert(TIsDerivedFrom<TLightProxyClass, ALightProxyActor>::IsDerived, "Light proxy actor type must derive from ALightProxyActor");

		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient; // Make sure this actor is not part of the undo redo (default value is RF_Transitional)
#if WITH_EDITOR
		SpawnParameters.bHideFromSceneOutliner = true;
		SpawnParameters.bTemporaryEditorActor = true;
#endif // WITH_EDITOR

		TLightProxyClass* DerivedProxy = Cast<TLightProxyClass>(World->SpawnActor(TLightProxyClass::StaticClass(), nullptr, SpawnParameters));
		return DerivedProxy;
	}
}