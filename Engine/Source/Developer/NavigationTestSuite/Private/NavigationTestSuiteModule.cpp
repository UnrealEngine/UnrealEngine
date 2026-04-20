// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "NavigationTest"

class FNavigationTestSuiteModule : public IModuleInterface
{
};

IMPLEMENT_MODULE(FNavigationTestSuiteModule, NavigationTestSuite)

#undef LOCTEXT_NAMESPACE
