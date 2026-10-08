// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoDispatcherDebugInfo.h"
#include "Modules/ModuleInterface.h"
#include "Templates/UniquePtr.h"

class FMountInspectorModel;

class FMountInspectorModule final : public IModuleInterface
{
public:
	static FMountInspectorModule& Get();

	virtual ~FMountInspectorModule();

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

#if UE_WITH_IODISPATCHER_DEBUG_INFO
	FMountInspectorModel& GetModel() const
	{
		return *Model;
	}

private:
	TUniquePtr<FMountInspectorModel> Model;
#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
};
