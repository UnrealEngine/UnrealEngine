// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Baseline with Core, not Engine. Renderer doesn't use the full extent of the Engine types, so anything more here would be wasteful.
#include "CoreSharedPCH.h"

// The most expensive private renderer headers, included by the majority of this module's
// translation units (per-TU parse costs measured with ClangBuildAnalyzer).
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "BasePassRendering.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
