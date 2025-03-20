// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <variant>
#include "Containers/Map.h"
#include "Elements/Common/TypedElementQueryConditions.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Logging/LogMacros.h"
#include "UObject/ObjectMacros.h"

#include "TypedElementDatabaseUI.generated.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class ICompatibilityProvider;
} // namespace UE::Editor::DataStorage

TEDSCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogEditorDataStorageUI, Log, All);

UCLASS()
class TEDSCORE_API UEditorDataStorageUi final
	: public UObject
	, public UE::Editor::DataStorage::IUiProvider
{
	GENERATED_BODY()

public:
	~UEditorDataStorageUi() override = default;

	void Initialize(
		UE::Editor::DataStorage::ICoreProvider* StorageInterface, 
		UE::Editor::DataStorage::ICompatibilityProvider* StorageCompatibilityInterface);
	void Deinitialize();

	void RegisterWidgetPurpose(FName Purpose, EPurposeType Type, FText Description) override;

	bool RegisterWidgetFactory(FName Purpose, const UScriptStruct* Constructor) override;
	bool RegisterWidgetFactory(FName Purpose, const UScriptStruct* Constructor,
		UE::Editor::DataStorage::Queries::FConditions Columns) override;
	bool RegisterWidgetFactory(FName Purpose, TUniquePtr<FTypedElementWidgetConstructor>&& Constructor) override;
	bool RegisterWidgetFactory(FName Purpose, TUniquePtr<FTypedElementWidgetConstructor>&& Constructor,
		UE::Editor::DataStorage::Queries::FConditions Columns) override;

	void CreateWidgetConstructors(FName Purpose,
		const UE::Editor::DataStorage::FMetaDataView& Arguments,
		const UE::Editor::DataStorage::IUiProvider::WidgetConstructorCallback& Callback) override;
	void CreateWidgetConstructors(FName Purpose, EMatchApproach MatchApproach, TArray<TWeakObjectPtr<const UScriptStruct>>& Columns,
		const UE::Editor::DataStorage::FMetaDataView& Arguments,
		const UE::Editor::DataStorage::IUiProvider::WidgetConstructorCallback& Callback) override;

	void ConstructWidgets(FName Purpose, const UE::Editor::DataStorage::FMetaDataView& Arguments,
		const UE::Editor::DataStorage::IUiProvider::WidgetCreatedCallback& ConstructionCallback) override;
	TSharedPtr<SWidget> ConstructWidget(UE::Editor::DataStorage::RowHandle Row, FTypedElementWidgetConstructor& Constructor,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	void ListWidgetPurposes(const WidgetPurposeCallback& Callback) const override;

	bool SupportsExtension(FName Extension) const override;
	void ListExtensions(TFunctionRef<void(FName)> Callback) const override;

	/** Create the container widget that every TEDS UI widget is stored in */
	virtual TSharedPtr<UE::Editor::DataStorage::ITedsWidget> CreateContainerTedsWidget(UE::Editor::DataStorage::RowHandle UiRowHandle) const override;
	
	/** Get the table where TEDS UI widgets are stored */
	virtual UE::Editor::DataStorage::TableHandle GetWidgetTable() const override;

private:
	struct FWidgetFactory
	{
	public:
		using ConstructorType = std::variant<const UScriptStruct*, TUniquePtr<FTypedElementWidgetConstructor>>;
		ConstructorType Constructor;

		FWidgetFactory() = default;
		explicit FWidgetFactory(const UScriptStruct* InConstructor);
		explicit FWidgetFactory(TUniquePtr<FTypedElementWidgetConstructor>&& InConstructor);
		FWidgetFactory(const UScriptStruct* InConstructor, UE::Editor::DataStorage::Queries::FConditions&& InColumns);
		FWidgetFactory(TUniquePtr<FTypedElementWidgetConstructor>&& InConstructor, UE::Editor::DataStorage::Queries::FConditions&& InColumns);
		const UE::Editor::DataStorage::Queries::FConditions& GetConditions(UE::Editor::DataStorage::ICoreProvider* DataStorage) const;

	private:
		// Private and mutable so we can control access to it via GetConditions() to compile the conditions on demand
		mutable UE::Editor::DataStorage::Queries::FConditions Columns;
	};

	struct FPurposeInfo
	{	
		TArray<FWidgetFactory> Factories;
		FText Description;
		EPurposeType Type;
		bool bIsSorted{ false }; //< Whether or not the array of factories needs to be sorted. The factories themselves are already sorted.
	};

	void CreateStandardArchetypes();

	bool CreateSingleWidgetConstructor(
		const FWidgetFactory::ConstructorType& Constructor,
		const UE::Editor::DataStorage::FMetaDataView& Arguments,
		TArray<TWeakObjectPtr<const UScriptStruct>> MatchedColumnTypes,
		const UE::Editor::DataStorage::Queries::FConditions& QueryConditions,
		const UE::Editor::DataStorage::IUiProvider::WidgetConstructorCallback& Callback);

	void CreateWidgetInstance(
		FTypedElementWidgetConstructor& Constructor,
		const UE::Editor::DataStorage::FMetaDataView& Arguments,
		const UE::Editor::DataStorage::IUiProvider::WidgetCreatedCallback& ConstructionCallback);

	void CreateWidgetConstructors_LongestMatch(
		const TArray<FWidgetFactory>& WidgetFactories, 
		TArray<TWeakObjectPtr<const UScriptStruct>>& Columns, 
		const UE::Editor::DataStorage::FMetaDataView& Arguments,
		const UE::Editor::DataStorage::IUiProvider::WidgetConstructorCallback& Callback);
	void CreateWidgetConstructors_ExactMatch(
		const TArray<FWidgetFactory>& WidgetFactories,
		TArray<TWeakObjectPtr<const UScriptStruct>>& Columns,
		const UE::Editor::DataStorage::FMetaDataView& Arguments,
		const UE::Editor::DataStorage::IUiProvider::WidgetConstructorCallback& Callback);
	void CreateWidgetConstructors_SingleMatch(
		const TArray<FWidgetFactory>& WidgetFactories,
		TArray<TWeakObjectPtr<const UScriptStruct>>& Columns,
		const UE::Editor::DataStorage::FMetaDataView& Arguments,
		const UE::Editor::DataStorage::IUiProvider::WidgetConstructorCallback& Callback);

	UE::Editor::DataStorage::TableHandle WidgetTable{ UE::Editor::DataStorage::InvalidTableHandle };
	
	TMap<FName, FPurposeInfo> WidgetPurposes;
	
	UE::Editor::DataStorage::ICoreProvider* Storage{ nullptr };
	UE::Editor::DataStorage::ICompatibilityProvider* StorageCompatibility{ nullptr };
};