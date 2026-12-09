// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraphSubobjectEditorUtil.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "SceneGraphUtil.h"
#include "SubobjectData.h"
#include "SubobjectDataAdapterBase.h"
#include "Columns/EntityIdentificationColumns.h"


bool UE::SceneGraphEditorUtil::RepresentsSceneGraphItem(
	const UE::Editor::DataStorage::ICoreProvider& CoreProvider,
	const FSubobjectDataSubsystemContextData_TedsRow& ContextData)
{
	return
		RepresentsSceneGraphEntity(CoreProvider,ContextData) ||
		RepresentsSceneGraphComponent(CoreProvider,ContextData);
}

bool UE::SceneGraphEditorUtil::RepresentsSceneGraphEntity(
	const UE::Editor::DataStorage::ICoreProvider& CoreProvider,
	const FSubobjectDataSubsystemContextData_TedsRow& ContextData)
{
	return CoreProvider.HasColumns<FSceneGraphSubobjectEntity>(ContextData.GetRow());
}

bool UE::SceneGraphEditorUtil::RepresentsSceneGraphComponent(
	const UE::Editor::DataStorage::ICoreProvider& CoreProvider,
	const FSubobjectDataSubsystemContextData_TedsRow& ContextData)
{
	return CoreProvider.HasColumns<FSceneGraphSubobjectComponent>(ContextData.GetRow());
}

TArray<UE::Editor::DataStorage::RowHandle, TInlineAllocator<1>> UE::SceneGraphEditorUtil::GetRepresentedItems(
	const  UE::Editor::DataStorage::ICoreProvider& CoreProvider,
	const FSubobjectDataSubsystemContextData_TedsRow& ContextData)
{
	using namespace UE::Editor::DataStorage;

	TArray<UE::Editor::DataStorage::RowHandle, TInlineAllocator<1>> ToReturn;
	if (const FSubobjectDataSubsystemRowReferenceCollection* Collection = CoreProvider.GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(ContextData.GetRow()))
	{
		ToReturn.Append(Collection->Rows);
	}
	return ToReturn;
	
}

UClass* UE::SceneGraphEditorUtil::GetRepresentedClass(const UE::Editor::DataStorage::ICoreProvider& CoreProvider, const FSubobjectDataSubsystemContextData_TedsRow& ContextData)
{
	using namespace UE::Editor::DataStorage;

	const FSceneGraphSubobjectRepresentedClass* Column = CoreProvider.GetColumn<FSceneGraphSubobjectRepresentedClass>(ContextData.GetRow());
	if (Column)
	{
		return Column->RepresentedClass.Get();
	}
	return nullptr;
}

const UClass* UE::SceneGraphEditorUtil::GetDisplayedClass(const UE::Editor::DataStorage::ICoreProvider& CoreProvider, const FSubobjectDataSubsystemContextData_TedsRow& ContextData)
{
	using namespace UE::Editor::DataStorage;

	const FSceneGraphSubobjectRepresentedClass* Column = CoreProvider.GetColumn<FSceneGraphSubobjectRepresentedClass>(ContextData.GetRow());
	if (!Column)
	{
		return nullptr;
	}
	if (const UClass* DisplayedClass = Column->DisplayedClass.Get())
	{
		return DisplayedClass;
	}
	return Column->RepresentedClass.Get();
}

int32 UE::SceneGraphEditorUtil::GetRepresentedClassInstances(const UE::Editor::DataStorage::ICoreProvider& CoreProvider, const FSubobjectDataSubsystemContextData_TedsRow& ContextData)
{
	using namespace UE::Editor::DataStorage;

	const FSceneGraphSubobjectNumRepresentedClassInstances* Column = CoreProvider.GetColumn<FSceneGraphSubobjectNumRepresentedClassInstances>(ContextData.GetRow());
	if (Column)
	{
		return Column->NumInstances;
	}
	return 0;
}

bool UE::SceneGraphEditorUtil::IsRemovedComponentRow(const FSubobjectData& SubobjectData)
{
	if (const FSubobjectDataSubsystemContextData_TedsRow* TedsRow =
		SubobjectData.GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>())
	{
		using namespace UE::Editor::DataStorage;
		const ICoreProvider* CoreProvider = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		return CoreProvider && CoreProvider->HasColumns<FPrefabRemovedComponentColumn>(TedsRow->GetRow());
	}
	return false;
}
