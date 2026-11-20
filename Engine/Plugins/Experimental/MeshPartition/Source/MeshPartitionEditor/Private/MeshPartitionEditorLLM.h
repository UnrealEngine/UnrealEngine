// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/LowLevelMemTracker.h"

LLM_DECLARE_TAG(MeshPartition);

// Modifier processing in build tasks. Includes the result meshes kept by preview sections.
LLM_DECLARE_TAG(MeshPartition_Build);
LLM_DECLARE_TAG(MeshPartition_UVLayout);
LLM_DECLARE_TAG(MeshPartition_ChannelTextures);
LLM_DECLARE_TAG(MeshPartition_PreviewSection);
LLM_DECLARE_TAG(MeshPartition_Transformers);
