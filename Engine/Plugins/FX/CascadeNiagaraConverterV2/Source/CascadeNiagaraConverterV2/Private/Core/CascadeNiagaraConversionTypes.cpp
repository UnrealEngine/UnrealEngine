// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Core/CascadeNiagaraConversionTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CascadeNiagaraConversionTypes)

TArray<FRichCurveKey> FCascadeConvRichCurveKey::KeysToBase(const TArray<FCascadeConvRichCurveKey>& InKeyBPs)
{
	TArray<FRichCurveKey> Keys;
	Keys.AddUninitialized(InKeyBPs.Num());
	for (int32 i = 0; i < InKeyBPs.Num(); ++i)
	{
		Keys[i] = InKeyBPs[i];
	}
	return Keys;
}

FNiagaraEventScriptProperties FCascadeConvEventHandlerAddAction::GetEventScriptProperties() const
{
	FNiagaraEventScriptProperties EventScriptProperties;
	EventScriptProperties.ExecutionMode = ExecutionMode;
	EventScriptProperties.SpawnNumber = SpawnNumber;
	EventScriptProperties.MaxEventsPerFrame = MaxEventsPerFrame;
	EventScriptProperties.SourceEmitterID = SourceEmitterID;
	EventScriptProperties.SourceEventName = SourceEventName;
	EventScriptProperties.bRandomSpawnNumber = bRandomSpawnNumber;
	EventScriptProperties.MinSpawnNumber = MinSpawnNumber;
	// The handler runs after the update script, so recapturing would make Particles.Initial.* include this frame's scales.
	EventScriptProperties.UpdateAttributeInitialValues = false;
	return EventScriptProperties;
}
