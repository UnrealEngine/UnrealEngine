// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

// No runtime behaviour of its own. It exists so the automation tests compile and register, and so the MetaSound and
// AudioTestHelper dependencies load. Lives under Engine/Plugins/Tests so any project can enable it. These tests drive
// operators straight from the registry, for graph-based tests use MetaSound's FNodeTestGraphBuilder instead.
IMPLEMENT_MODULE(FDefaultModuleImpl, MetasoundTests);
