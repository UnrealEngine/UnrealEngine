// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by PrecompiledHeader.cpp.

#pragma once

#include "AutoRTFM.h"

// C linkage so the name the consumer's diagnostic reports is the same on every
// target. Deliberately unannotated, so the mode this ends up with is the one
// the .adm declares for the directory this header sits in.
extern "C" void DefaultedInInnerModule();
