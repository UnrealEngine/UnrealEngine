// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Elements/Framework/ColumnOperationBuilder.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Queries/QueryContextCapabilities/ContextEnvironment.h"

class FName;
class FText;
struct FMassEntityHandle;

namespace UE::Editor::DataStorage::Queries
{
	struct FDirectContextEnvironment;
	struct FProcessorContextEnvironment;

	/**
	 * Creates and removes statistics groups and looks statistics up. Only offered by the direct API, since adding a group has to
	 * return its root and a lookup reads rows a query callback hasn't requested access to.
	 */
	class FStatManagementContextCapability : public ImplementsContextCapability<StatManagement>
	{
	public:
		static RowHandle FindOrAddStatGroup(FDirectContextEnvironment& Environment, const FName& Group, const FText& Description);
		static void RemoveStatGroup(FDirectContextEnvironment& Environment, const FName& Group);
		static RowHandle FindStat(const FDirectContextEnvironment& Environment, RowHandle Parent, const FName& StatName);
		static void ListStats(const FDirectContextEnvironment& Environment, RowHandle Parent, TFunctionRef<void(RowHandle)> Callback);
	};

	/**
	 * Publishes statistics. The direct API, including query contexts that run on it, adds and removes statistics immediately.
	 * Processor and observer callbacks queue the change, which is applied when the phase is flushed.
	 */
	class FStatsContextCapability : public ImplementsContextCapability<Stats>
	{
	public:
		static RowHandle FindStatGroup(const IContextEnvironment& Environment, const FName& Group);

		static FBuilderScope AddStat(FDirectContextEnvironment& Environment,
			RowHandle Parent, const FName& StatName, const FText& Description);
		static FBuilderScope AddStat(FDirectContextEnvironment& Environment,
			const FName& Group, const FName& StatName, const FText& Description);
		static FBuilderScope AddStat(FDirectContextEnvironment& Environment,
			RowHandle ReservedRow, RowHandle Parent, const FName& StatName, const FText& Description);
		static FBuilderScope AddStat(FDirectContextEnvironment& Environment,
			RowHandle ReservedRow, const FName& Group, const FName& StatName, const FText& Description);
		static FBuilderScope AddStat(FProcessorContextEnvironment& Environment,
			RowHandle Parent, const FName& StatName, const FText& Description);
		static FBuilderScope AddStat(FProcessorContextEnvironment& Environment,
			const FName& Group, const FName& StatName, const FText& Description);
		static FBuilderScope AddStat(FProcessorContextEnvironment& Environment,
			RowHandle ReservedRow, RowHandle Parent, const FName& StatName, const FText& Description);
		static FBuilderScope AddStat(FProcessorContextEnvironment& Environment,
			RowHandle ReservedRow, const FName& Group, const FName& StatName, const FText& Description);

		static void RemoveStat(FDirectContextEnvironment& Environment, RowHandle Stat);
		static void RemoveStat(FProcessorContextEnvironment& Environment, RowHandle Stat);

		static FHierarchyHandle GetStatHierarchy(const IContextEnvironment& Environment);

	private:
		/** Group takes precedence over Parent when it isn't NAME_None. */
		static FBuilderScope AddStatImmediately(FDirectContextEnvironment& Environment,
			RowHandle ReservedRow, RowHandle Parent, const FName& Group, const FName& StatName, const FText& Description);
		static FBuilderScope AddStatToTable(FDirectContextEnvironment& Environment,
			RowHandle ReservedRow, RowHandle Parent, const FName& Group, const FName& StatName, const FText& Description);
		/** Group takes precedence over Parent when it isn't NAME_None. */
		static FBuilderScope QueueAddStat(FProcessorContextEnvironment& Environment,
			RowHandle ReservedRow, RowHandle Parent, const FName& Group, const FName& StatName, const FText& Description);
		static FBuilderScope QueueAddStatToEntity(FProcessorContextEnvironment& Environment,
			FMassEntityHandle Entity, RowHandle Parent, const FName& Group, const FName& StatName, const FText& Description);
	};
} // namespace UE::Editor::DataStorage::Queries
