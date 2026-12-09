// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "Logging/LogMacros.h"
#include "Modules/ModuleInterface.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FObjectPreSaveContext;
class UConversationDatabase;
class UObject;
class UPackage;

COMMONCONVERSATIONGRAPH_API DECLARE_LOG_CATEGORY_EXTERN(LogCommonConversationGraph, Display, All);

class FCommonConversationGraphModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void HandlePreSavePackage(UPackage* Package, FObjectPreSaveContext ObjectSaveContext);
	void HandleBeginPIE(bool bIsSimulating);
	void HandleRecompileRequested(UConversationDatabase& Database);
	void RecompilePendingDatabases();

	/** Duplicated databases waiting for the tick after their duplication to be recompiled, and the one-shot ticker that will do it. */
	TArray<TWeakObjectPtr<UConversationDatabase>> PendingRecompiles;
	FTSTicker::FDelegateHandle PendingRecompileTicker;
};
