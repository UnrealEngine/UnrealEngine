// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

/** Compiles the VectorVM automation tests. They need the optimizer, which only exists with editor-only data. */
#define WITH_VECTORVM_TESTS (WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA)
