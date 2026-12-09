// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "MassIrisReplicationTest"

class FMassIrisReplicationTestSuiteModule : public IModuleInterface
{
};

IMPLEMENT_MODULE(FMassIrisReplicationTestSuiteModule, MassIrisReplicationTestSuite)

#undef LOCTEXT_NAMESPACE
