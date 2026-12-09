// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityTreeItem.h"

#include "TedsOutlinerImpl.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

TSharedRef<SWidget> FEntityTreeItem::GenerateLabelWidget(ISceneOutliner& Outliner, const STableRow<FSceneOutlinerTreeItemPtr>& ItemRow)
{
	using namespace UE::Editor::DataStorage;
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);

	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	RowHandle EntityRow = Compatibility->FindRowWithCompatibleObject(Actor.Get());
	
	RowHandle OutlinerRow = Storage->LookupMappedRow(UE::Editor::Outliner::MappingDomain, FMapKey(Outliner.GetOutlinerIdentifier()));

	IUiProvider::FPurposeID LabelWidgetPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", NAME_None).GeneratePurposeID());
	return UE::Editor::Outliner::FTedsOutlinerImpl::CreateLabelWidget(*Storage, *StorageUi, LabelWidgetPurpose, EntityRow, OutlinerRow, *this, ItemRow);
}
