// Copyright Epic Games, Inc. All Rights Reserved.

// Compiled into a precompiled header by PrecompiledHeader.cpp.

#pragma once

#include "AutoRTFM.h"

// C linkage so the name the consumer's diagnostic reports is the same on every
// target. Deliberately unannotated, so the mode this ends up with is the one
// the .adm declares for the directory this header sits in.
extern "C" void DefaultedInInnerModule();
