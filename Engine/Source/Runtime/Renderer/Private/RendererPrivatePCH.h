// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Baseline parity with the Engine shared PCH this module used before switching to a private PCH.
#include "EngineSharedPCH.h"

// The most expensive private renderer headers, included by the majority of this module's
// translation units (per-TU parse costs measured with ClangBuildAnalyzer).
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "BasePassRendering.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
