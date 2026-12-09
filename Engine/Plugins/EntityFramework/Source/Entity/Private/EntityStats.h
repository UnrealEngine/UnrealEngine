// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ProfilingDebugging/CsvProfilerConfig.h"

#if (CSV_PROFILER_STATS && !UE_BUILD_SHIPPING)

namespace verse
{
	class component;
	class entity;
}

namespace UE::Entity::CSVStats
{
	void RegisterCSVWriter();
	void UnregisterCSVWriter();

	void OnEntityCreated(verse::entity* Entity);
	void OnEntityDestroyed(verse::entity* Entity);

	void OnComponentCreated(verse::component* Component);
	void OnComponentDestroyed(verse::component* Component);

} // end namespace UE::Entity::CSVStats

#endif //#if (CSV_PROFILER_STATS && !UE_BUILD_SHIPPING)
