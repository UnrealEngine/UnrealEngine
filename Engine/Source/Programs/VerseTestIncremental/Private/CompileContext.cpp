// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileContext.h"

// TODO: this needs to change to a fiber-local global, so that each fiber running a compiler function has its own current context.
ICompileContext* GCurrentCompileContext = nullptr;
