// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IO/IoDispatcherDebugInfo.h"
#include "Modules/ModuleInterface.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Templates/UniquePtr.h"

class FMountInspectorModel;

class FMountInspectorModule final : public IModuleInterface
{
public:
	static FMountInspectorModule& Get();

	virtual ~FMountInspectorModule();

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	FMountInspectorModel& GetModel() const
	{
		return *Model;
	}

private:
	TUniquePtr<FMountInspectorModel> Model;
};

#else

/** The debug info is compiled out, so there is nothing to inspect. */
class FMountInspectorModule final : public IModuleInterface
{
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
