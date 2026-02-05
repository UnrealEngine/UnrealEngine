// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringFwd.h"
#include "Templates/PimplPtr.h"

#define UE_API DESKTOPPLATFORM_API

class FTargetReceiptBuildWorkerFactory;

/**
 * Globally registers a UE::DerivedData::IBuildWorkerFactory instance that runs an executable built by UnrealBuildTool.
 * UnrealBuildTool provides the executable information through a TargetReceipt file.
 */
class FTargetReceiptBuildWorker final
{
public:
	UE_API FTargetReceiptBuildWorker(FStringView TargetReceiptFilePath);
	UE_API ~FTargetReceiptBuildWorker();

	FTargetReceiptBuildWorker(const FTargetReceiptBuildWorker&) = delete;
	FTargetReceiptBuildWorker& operator=(const FTargetReceiptBuildWorker&) = delete;

private:
	TPimplPtr<FTargetReceiptBuildWorkerFactory> Factory;
};

#undef UE_API
