// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaDataOutliner/EntityMetaDataOutlinerIntegration.h"

#include "Columns/EntityMetaDataColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "ISceneOutliner.h"
#include "TedsOutlinerImpl.h"

namespace UE::EntityEditor::MetaDataOutliner
{
	namespace Private
	{
		/** The outliners that show the metadata rows. Weak: an outliner closes on its own. */
		static TArray<TWeakPtr<ISceneOutliner>>& GetRegisteredOutliners()
		{
			static TArray<TWeakPtr<ISceneOutliner>> Outliners;
			return Outliners;
		}

		static void AddSimpleAny(UE::Editor::DataStorage::FQueryDescription& InOutQueryDescription, const UScriptStruct* InType)
		{
			using namespace UE::Editor::DataStorage;
			InOutQueryDescription.ConditionTypes.Add(FQueryDescription::EOperatorType::SimpleAny);
			InOutQueryDescription.ConditionOperators.AddZeroed_GetRef().Type = InType;
		}
	}

	void AddToOutlinerQuery(UE::Editor::DataStorage::FQueryDescription& InOutQueryDescription)
	{
		Private::AddSimpleAny(InOutQueryDescription, FEntityMetaDataTag::StaticStruct());
	}

	void AddToObserverQueries(UE::Editor::Outliner::FTedsOutlinerParams& InOutOutlinerParams)
	{
		if (InOutOutlinerParams.RemoveObserverQuery.IsSet())
		{
			Private::AddSimpleAny(InOutOutlinerParams.RemoveObserverQuery.GetValue(), FEntityMetaDataTag::StaticStruct());
		}
		if (InOutOutlinerParams.AddObserverQuery.IsSet())
		{
			Private::AddSimpleAny(InOutOutlinerParams.AddObserverQuery.GetValue(), FEntityMetaDataTag::StaticStruct());
		}
	}

	bool IsMetaDataRow(const UE::Editor::DataStorage::ICoreProvider& InStorage, UE::Editor::DataStorage::RowHandle InRow)
	{
		return InStorage.HasColumns<FEntityMetaDataTag>(InRow);
	}

	bool IsMetaDataTable(const UE::Editor::DataStorage::ICoreProvider& InStorage, UE::Editor::DataStorage::TableHandle InTable)
	{
		return InStorage.TableHasColumns<FEntityMetaDataTag>(InTable);
	}

	void RegisterOutliner(const TSharedPtr<ISceneOutliner>& InOutliner)
	{
		check(IsInGameThread());
		if (InOutliner.IsValid())
		{
			TArray<TWeakPtr<ISceneOutliner>>& Outliners = Private::GetRegisteredOutliners();
			Outliners.RemoveAll([](const TWeakPtr<ISceneOutliner>& Outliner) { return !Outliner.IsValid(); });
			Outliners.AddUnique(InOutliner);
		}
	}

	void RequestFullRefresh()
	{
		check(IsInGameThread());
		TArray<TWeakPtr<ISceneOutliner>>& Outliners = Private::GetRegisteredOutliners();
		Outliners.RemoveAll([](const TWeakPtr<ISceneOutliner>& Outliner) { return !Outliner.IsValid(); });
		for (const TWeakPtr<ISceneOutliner>& Outliner : Outliners)
		{
			if (const TSharedPtr<ISceneOutliner> OutlinerPin = Outliner.Pin())
			{
				OutlinerPin->FullRefresh();
			}
		}
	}
}
