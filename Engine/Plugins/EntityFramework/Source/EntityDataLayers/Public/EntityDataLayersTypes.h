// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "Entity.h"
#include "StreamingFilter.h"
#include "UObject/Object.h"
#include "VerseField.h"
#include "VerseType.h"

#include "EntityDataLayers.data_layer_state.gen.h"
#include "EntityDataLayers.data_layer.gen.h"
#include "EntityDataLayers.gameplay_data_layer.gen.h"
#include "EntityDataLayers.any_data_layer.gen.h"
#include "EntityDataLayers.all_data_layer.gen.h"
#include "EntityDataLayers.data_layer_runtime_component.gen.h"
#include "EntityDataLayers.gen.h"

// Native side of Source/EntityDataLayers/Verse/EntityDataLayers.native.verse.
namespace verse
{
	// A data layer is a streaming filter (EntityStreaming, StreamingFilter.h) whose state Verse computes.
	class data_layer : public streaming_filter
	{
		DATA_LAYER_BODY()
	};

	class gameplay_data_layer : public data_layer
	{
		GAMEPLAY_DATA_LAYER_BODY()

	public:
		inline Edata_layer_state GetInitialState() const
		{
			return InitialState.Get();
		}

		TVal<Edata_layer_state> InitialState;
	};

	class any_data_layer : public data_layer
	{
		ANY_DATA_LAYER_BODY()

	public:
		TVal<TArray<verse::subtype<verse::data_layer>>> Layers;
	};

	class all_data_layer : public data_layer
	{
		ALL_DATA_LAYER_BODY()

	public:
		TVal<TArray<verse::subtype<verse::data_layer>>> Layers;
	};

	class data_layer_runtime_component : public component
	{
		DATA_LAYER_RUNTIME_COMPONENT_BODY()
	};
} // namespace verse
