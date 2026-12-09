// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "DataStorage/CommonTypes.h"

#include "DataStorage/Handles.h"
#include "Elements/Framework/ColumnOperationBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "TedsTypeInfoFactory.generated.h"

struct FSolBuildResults;

enum class EPackageReloadPhase : uint8;
class FPackageReloadedEvent;

class UStruct;
class UScriptStruct;
class UClass;
class UVerseClass;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class ICompatibilityProvider;
	class IHierarchyAccessInterface;

	namespace Internal
	{
		struct FClassFilterContext;
	} // Internal
} // UE::Editor::DataStorage

UCLASS()
class UTypeInfoFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:

	virtual ~UTypeInfoFactory() override = default;

	//~ Begin UEditorDataStorageFactory interface
	void PreRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::ICompatibilityProvider& DataStorageCompatability) override;
	void RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	//~ End UEditorDataStorageFactory interface

	TEDSTYPEINFO_API void ClearAllTypeInfo();
	TEDSTYPEINFO_API void RefreshAllTypeInfo();

	UE::Editor::DataStorage::RowHandle AddTypeInfo(UE::Editor::DataStorage::ICoreProvider& DataStorage, const UStruct* Type);

private:

	void OnDatabaseUpdateCompleted();
	void OnPackageReloaded(EPackageReloadPhase InPackageReloadPhase, FPackageReloadedEvent* InPackageReloadedEvent);

	template <class Type>
	void PopulateTypeInfo();

	template <class TagToClear>
	void ClearTypeInfoByTag();

	bool TryAddTypeInfo(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		const UE::Editor::DataStorage::Internal::FClassFilterContext& ClassFilter, const UStruct* InTypeInfo,
		UE::Editor::DataStorage::RowHandle& OutTypeRowHandle);
	void AddPropertyInfo(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle OwnerTypeRowHandle, const UStruct* InTypeInfo);

	bool FilterStructInfo(const UStruct* StructInfo);
	bool FilterClassInfo(const UE::Editor::DataStorage::Internal::FClassFilterContext& ClassFilter, const UClass* ClassInfo);

	void AddCommonColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::Queries::FBuilderScope& Scope,
		const UStruct* InTypeInfo);
	void AddStructColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::Queries::FBuilderScope& Scope,
		const UScriptStruct* InStructInfo);
	void AddClassColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::Queries::FBuilderScope& Scope,
		const UClass* InClassInfo);
	void AddPlaceholderColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::Queries::FBuilderScope& Scope,
		const UClass* InClassInfo);
	void AddVerseColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::Queries::FBuilderScope& Scope,
		const UVerseClass* InVerseTypeInfo);
	void AddIdoColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::Queries::FBuilderScope& Scope,
		UE::Editor::DataStorage::RowHandle TypeRowHandle, const UVerseClass* InVerseTypeInfo);

	void InitializePropertyColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle TypeRowhandle,
		UE::Editor::DataStorage::RowHandle PropertyRowhandle, const FProperty* InPropertyInfo);

	bool bRefreshTypeInfoQueued = false;

	UE::Editor::DataStorage::TableHandle PropertyTable = UE::Editor::DataStorage::InvalidTableHandle;
	// Derived from PropertyTable with the hierarchy columns and tags already present, indexed by the bits below
	static constexpr int32 PropertyTableMutableBit = 1;
	static constexpr int32 PropertyTableVerseBit = 2;
	UE::Editor::DataStorage::TableHandle PropertyTables[4] = {
		UE::Editor::DataStorage::InvalidTableHandle, UE::Editor::DataStorage::InvalidTableHandle,
		UE::Editor::DataStorage::InvalidTableHandle, UE::Editor::DataStorage::InvalidTableHandle };
	UE::Editor::DataStorage::FHierarchyHandle PropertyHierarchyHandle;
};
