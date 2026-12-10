// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"

#include "DataStorage/Features.h"
#include "Elements/Framework/TedsSlateMetaData.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Widgets/SWidget.h"

namespace UE::Editor::DataStorage
{
	TSharedRef<ISlateMetaData> MakeWidgetScopeMetaData(RowHandle ScopeRow)
	{
		return MakeShared<FSlateTedsRowMetaData>([ScopeRow](RowHandle WidgetRow)
		{
			if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
			{
				if (Storage->IsRowAvailable(ScopeRow) && Storage->IsRowAvailable(WidgetRow))
				{
					Storage->CreateRelation(Storage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow, ScopeRow);
				}
			}
		});
	}

	RowHandle GetWidgetScopeRow(const SWidget& Widget)
	{
		const TSharedPtr<FSlateTedsRowMetaData> MetaData = Widget.GetMetaData<FSlateTedsRowMetaData>();
		if (!MetaData)
		{
			return InvalidRowHandle;
		}

		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			const RowHandle WidgetRow = MetaData->GetWidgetRow();
			if (Storage->IsRowAvailable(WidgetRow))
			{
				return Storage->GetRelationObject(Storage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow);
			}
		}
		return InvalidRowHandle;
	}
}
