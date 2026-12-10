// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

/** Compiles the VectorVM automation tests. They need the optimizer, which only exists with editor-only data. */
#define WITH_VECTORVM_TESTS (WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA)
