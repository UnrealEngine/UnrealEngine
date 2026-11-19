// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

// Tests only. They need the editor's batch retarget, which the runtime RigMapperOp module cannot depend on.
IMPLEMENT_MODULE(FDefaultModuleImpl, RigMapperOpTests)
