// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "PlayCheckInputRecord.h"

// manifest.json's input fields (manifest v8), written from the input record and the per-row state derived from it.
namespace UE::PlayCheck
{
	const TCHAR* GetInputEventKindName(EPlayCheckInputEventKind Kind);
	const TCHAR* GetInputValueTypeName(EPlayCheckInputValueType ValueType);

	// A value as its input's own components: one for a Boolean or an Axis1D, two for an Axis2D, three for an Axis3D.
	TArray<TSharedPtr<FJsonValue>> MakeInputValueJson(EPlayCheckInputValueType ValueType, const FVector& Value);

	// input_held, input_events and input_unregistered as null: the row carries no input state.
	void WriteInputRowNull(FJsonObject& Row);

	// input_held, input_events and input_unregistered for one saved frame of Record: empty arrays when nothing is
	// held, changed or flagged on it. A game reading (key_reach) is never written: the rows name only what PlayCheck sent.
	void WriteInputRowFields(FJsonObject& Row, const FPlayCheckPlayerInputRecord& Record, const FPlayCheckInputFrameState& Frame);

	// The top-level input object: what Record holds over the capture window FirstEngineFrame..LastEngineFrame. A game
	// reading (key_reach) is never written; each input lists the actions it reaches.
	TSharedRef<FJsonObject> MakeInputManifestJson(const FPlayCheckPlayerInputRecord& Record, int64 FirstEngineFrame, int64 LastEngineFrame);
}
