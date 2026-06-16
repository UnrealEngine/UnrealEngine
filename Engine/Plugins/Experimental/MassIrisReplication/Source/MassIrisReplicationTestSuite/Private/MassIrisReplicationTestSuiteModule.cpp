// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "MassIrisReplicationTest"

class FMassIrisReplicationTestSuiteModule : public IModuleInterface
{
};

IMPLEMENT_MODULE(FMassIrisReplicationTestSuiteModule, MassIrisReplicationTestSuite)

#undef LOCTEXT_NAMESPACE
