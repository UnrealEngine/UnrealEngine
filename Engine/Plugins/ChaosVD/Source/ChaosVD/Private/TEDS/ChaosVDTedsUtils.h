// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Elements/Common/EditorDataStorageFeatures.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"

/** Set of utility methods to interact with TEDS using CVD types */
namespace Chaos::VD::TedsUtils
{
	template<typename ColumnType, typename ObjectType>
	static void AddColumnToObject(ObjectType* Object)
	{
		using namespace UE::Editor::DataStorage;

		if (const IEditorDataStorageCompatibilityProvider* Compatibility = GetDataStorageFeature<IEditorDataStorageCompatibilityProvider>(CompatibilityFeatureName))
		{
			RowHandle Row = Compatibility->FindRowWithCompatibleObject(Object);
			if (IEditorDataStorageProvider* DataStorage = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName))
			{
				if (DataStorage->IsRowAvailable(Row))
				{
					DataStorage->AddColumn<ColumnType>(Row);
				}
				
			}
		}
	}

	template<typename ColumnType>
	static void AddColumnToHandle(UE::Editor::DataStorage::RowHandle Handle)
	{
		using namespace UE::Editor::DataStorage;

		if (IEditorDataStorageProvider* DataStorage = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName))
		{
			if (DataStorage->IsRowAvailable(Handle))
			{
				DataStorage->AddColumn<ColumnType>(Handle);
			}
		}
	}

	template<typename ColumnType>
	static void BatchAddOrRemoveColumn(TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows)
	{
		using namespace UE::Editor::DataStorage;

		if (IEditorDataStorageProvider* DataStorage = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName))
		{
			DataStorage->BatchAddRemoveColumns(Rows, { ColumnType::StaticStruct(), 1}, {});
		}
	}

	template<typename ColumnType>
	static void RemoveColumnToHandle(UE::Editor::DataStorage::RowHandle Handle)
	{
		using namespace UE::Editor::DataStorage;

		if (IEditorDataStorageProvider* DataStorage = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName))
		{
			if (DataStorage->IsRowAvailable(Handle))
			{
				DataStorage->RemoveColumn<ColumnType>(Handle);
			}
		}
	}

	template<typename ColumnType, typename ObjectType>
	static void RemoveColumnFromObject(ObjectType* Object)
	{
		using namespace UE::Editor::DataStorage;

		if (const IEditorDataStorageCompatibilityProvider* Compatibility = GetDataStorageFeature<IEditorDataStorageCompatibilityProvider>(CompatibilityFeatureName))
		{
			RowHandle Row = Compatibility->FindRowWithCompatibleObject(Object);

			if (IEditorDataStorageProvider* DataStorage = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName))
			{
				if (DataStorage->IsRowAvailable(Row))
				{
					DataStorage->RemoveColumn<ColumnType>(Row);
				}
			}
		}
	}

	template<typename ObjectType>
	static UE::Editor::DataStorage::RowHandle AddObjectToDataStorage(ObjectType* Object, IEditorDataStorageProvider* DataStorageInterface, IEditorDataStorageCompatibilityProvider* DataStorageCompatibility)
	{
		using namespace UE::Editor::DataStorage;
		if (DataStorageCompatibility != nullptr && DataStorageInterface != nullptr)
		{
			return DataStorageCompatibility->AddCompatibleObject(Object);
		}

		return InvalidRowHandle;
	}

	template<typename ObjectType>
	static UE::Editor::DataStorage::RowHandle AddObjectToDataStorage(ObjectType* Object)
	{
		using namespace UE::Editor::DataStorage;
		IEditorDataStorageProvider* DataStorageInterface = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName);
		IEditorDataStorageCompatibilityProvider* DataStorageCompatibility = GetMutableDataStorageFeature<IEditorDataStorageCompatibilityProvider>(CompatibilityFeatureName);

		return AddObjectToDataStorage(Object, DataStorageInterface, DataStorageCompatibility);	
	}

	template<typename ObjectType>
	static void RemoveObjectToFromDataStorage(ObjectType* Object, IEditorDataStorageCompatibilityProvider* DataStorageCompatibility)
	{
		if (DataStorageCompatibility != nullptr)
		{
			DataStorageCompatibility->RemoveCompatibleObject(Object);
		}
	}

	template<typename ObjectType>
	static void RemoveObjectToFromDataStorage(ObjectType* Object)
	{
		using namespace UE::Editor::DataStorage;
		IEditorDataStorageCompatibilityProvider* DataStorageCompatibility = GetMutableDataStorageFeature<IEditorDataStorageCompatibilityProvider>(CompatibilityFeatureName);
		RemoveObjectToFromDataStorage(Object, DataStorageCompatibility);
	}
}
