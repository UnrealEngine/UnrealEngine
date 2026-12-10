// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Queries/QueryContextCapabilities/ContextEnvironment.h"

namespace UE::Editor::DataStorage::Queries
{
	struct FDirectContextEnvironment;
	struct FProcessorContextEnvironment;

	class FRowManagementContextCapability : public ImplementsContextCapability<RowManagement>
	{
	public:
		static RowHandle ReserveRow(IContextEnvironment& Environment);

		static void RemoveRow(FDirectContextEnvironment& Environment, RowHandle Row);
		static void RemoveRow(FProcessorContextEnvironment& Environment, RowHandle Row);
	};
} // namespace UE::Editor::DataStorage::Queries
