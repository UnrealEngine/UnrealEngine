// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef DNACALIB2_MODULE_DISCARD

#include "DNACalib2Lib.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "FDNACalib2Lib"

DEFINE_LOG_CATEGORY(LogDNACalib2Lib);

void FDNACalib2Lib::StartupModule()
{
}

void FDNACalib2Lib::ShutdownModule()
{
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FDNACalib2Lib, DNACalib2Lib)

#endif  // DNACALIB2_MODULE_DISCARD

