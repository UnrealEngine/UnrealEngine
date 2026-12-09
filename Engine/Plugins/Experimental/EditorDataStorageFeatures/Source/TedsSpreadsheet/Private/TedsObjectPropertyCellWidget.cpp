// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsObjectPropertyCellWidget.h"

#include "Columns/SlateDelegateColumns.h"
#include "Columns/TedsPropertyNodeColumns.h"
#include "Columns/TedsSpreadsheetColumns.h"
#include "Containers/Ticker.h"
#include "DataStorage/Features.h"
#include "Misc/StringBuilder.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Framework/TypedElementSearcher.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsObjectPropertyValue.h"
#include "TedsPropertyRowHandle.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsObjectPropertyCellWidget)

#define LOCTEXT_NAMESPACE "TedsObjectPropertyCellWidget"

namespace UE::Editor::DataStorage::ObjectPropertyCell::Private
{
	FString GetRowPropertyText(const FTedsGetPropertySources& GetPropertySources, const ICoreProvider& Storage,
		const RowHandle Row, const FName SourceToken, const TArray<FName>& PropertyPath)
	{
		return FTedsObjectPropertyValue::GetTextForRow(GetPropertySources, Storage, Row, SourceToken, PropertyPath);
	}
	
	class FObjectPropertySorter
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::ComparativeSort, FTedsObjectPropertySortScratch>
	{
	public:
		FObjectPropertySorter(const FName InSourceToken, TArray<FName> InPropertyPath, FText InShortName, 
			FTedsGetPropertySources InGetPropertySources)
			: SourceToken(InSourceToken)
			, PropertyPath(MoveTemp(InPropertyPath))
			, ShortName(MoveTemp(InShortName))
			, GetPropertySources(MoveTemp(InGetPropertySources))
		{
			TStringBuilder<128> IdentifierBuilder;
			IdentifierBuilder << TEXT("ObjectProperty.") << SourceToken;
			for (const FName& PathElement : PropertyPath)
			{
				IdentifierBuilder << TEXT('.') << PathElement;
			}
			Identifier = FName(IdentifierBuilder.ToView());
		}
		
		virtual FText GetShortName() const override { return ShortName; }
		virtual FName GetIdentifier() const override { return Identifier; }
		
	protected:
		virtual void OnCacheScratch(const ICoreProvider& Storage, const RowHandle Row, FTedsObjectPropertySortScratch& OutScratch) const override
		{
			OutScratch.Text = GetRowPropertyText(GetPropertySources, Storage, Row, SourceToken, PropertyPath);
			OutScratch.bNumeric = OutScratch.Text.IsNumeric();
			OutScratch.Number = OutScratch.bNumeric ? FCString::Atod(*OutScratch.Text) : 0.0;
		}
		
		virtual int32 OnCompare(const ICoreProvider& Storage, const RowHandle Left, const FTedsObjectPropertySortScratch& LeftScratch,
			const RowHandle Right, const FTedsObjectPropertySortScratch& RightScratch) const override
		{
			if (LeftScratch.bNumeric != RightScratch.bNumeric)
			{
				return static_cast<int32>(RightScratch.bNumeric) - static_cast<int32>(LeftScratch.bNumeric);
			}
			if (LeftScratch.bNumeric && RightScratch.bNumeric)
			{
				return (LeftScratch.Number > RightScratch.Number) - (LeftScratch.Number < RightScratch.Number);
			}
			return LeftScratch.Text.Compare(RightScratch.Text, ESearchCase::IgnoreCase);
		}

	private:
		FName SourceToken;
		TArray<FName> PropertyPath;
		
		FText ShortName;
		FName Identifier;
		FTedsGetPropertySources GetPropertySources;
	};
	
	class FObjectPropertySearcher : public FColumnSearcherInterface
	{
	public:
		FObjectPropertySearcher(const FName InSourceToken, TArray<FName> InPropertyPath, FTedsGetPropertySources InGetPropertySources)
			: SourceToken(InSourceToken)
			, PropertyPath(MoveTemp(InPropertyPath))
			, GetPropertySources(MoveTemp(InGetPropertySources))
		{
		}
		
		virtual void GetSearchableString(FString& SearchableString, const ICoreProvider& Storage, const RowHandle Row) const override
		{
			SearchableString = GetRowPropertyText(GetPropertySources, Storage, Row, SourceToken, PropertyPath);
		}
		
	private:
		FName SourceToken;
		TArray<FName> PropertyPath;
		FTedsGetPropertySources GetPropertySources;
	};

	class STedsObjectPropertyTextCell : public SInlineEditableTextBlock
	{
	public:
		SLATE_BEGIN_ARGS(STedsObjectPropertyTextCell)
			: _DataStorage(nullptr)
			, _DataRow(InvalidRowHandle)
			, _WidgetRow(InvalidRowHandle)
			{}
			
			SLATE_ARGUMENT(ICoreProvider*, DataStorage)
			SLATE_ARGUMENT(RowHandle, DataRow)
			SLATE_ARGUMENT(RowHandle, WidgetRow)
			SLATE_ARGUMENT(FName, SourceToken)
			SLATE_ARGUMENT(TArray<FName>, PropertyPath)
			SLATE_ARGUMENT(FTedsGetPropertySources, GetPropertySources)
			SLATE_ARGUMENT(FTedsIsStructFieldWritable, IsFieldWritable)
			SLATE_ARGUMENT(FSimpleDelegate, OnValueCommitted)
			
		SLATE_END_ARGS()
		
		void Construct(const FArguments& InArgs)
		{
			DataStorage = InArgs._DataStorage;
			DataRow = InArgs._DataRow;
			WidgetRow = InArgs._WidgetRow;
			SourceToken = InArgs._SourceToken;
			PropertyPath = InArgs._PropertyPath;
			GetPropertySources = InArgs._GetPropertySources;
			IsFieldWritable = InArgs._IsFieldWritable;
			OnValueCommitted = InArgs._OnValueCommitted;
			
			FAttributeBinder WidgetRowBinder(WidgetRow, DataStorage);
			
			SInlineEditableTextBlock::Construct(
				SInlineEditableTextBlock::FArguments()
				.Text(this, &STedsObjectPropertyTextCell::GetValueText)
				.ToolTipText(this, &STedsObjectPropertyTextCell::GetToolTipTextValue)
				.IsReadOnly(this, &STedsObjectPropertyTextCell::IsValueReadOnly)
				.OnTextCommitted(this, &STedsObjectPropertyTextCell::HandleTextCommitted)
				.IsSelected(WidgetRowBinder.BindEvent(&FExternalWidgetSelectionColumn::IsSelected))
				.DoubleSelectDelay(0.0f)
			);
			
			if (DataStorage && DataStorage->IsRowAvailable(WidgetRow))
			{
				DataStorage->AddColumn<FWidgetEnterEditModeColumn>(WidgetRow, FWidgetEnterEditModeColumn{
					.OnEnterEditMode = MakeShared<FSimpleDelegate>(FSimpleDelegate::CreateSP(this, &STedsObjectPropertyTextCell::EnterEditingMode))
				});
			}
		}
		
	private:
		UObject* ResolveSourceObject() const
		{
			return DataStorage
				? FTedsObjectPropertyValue::ResolveSourceObject(GetPropertySources, *DataStorage, DataRow, SourceToken)
				: nullptr;
		}
		
		FText GetValueText() const
		{
			return FText::FromString(FTedsObjectPropertyValue::GetText(ResolveSourceObject(), PropertyPath));
		}
		
		FText GetToolTipTextValue() const
		{
			UObject* Object = ResolveSourceObject();
			if (const FProperty* LeafProperty = FTedsObjectPropertyValue::GetLeafProperty(Object, PropertyPath))
			{
				return FText::Format(LOCTEXT("CellToolTipFormat", "{0}\n{1}: {2}"), FText::FromString(Object->GetName()),
					LeafProperty->GetDisplayNameText(), FText::FromString(FTedsObjectPropertyValue::GetDisplayText(Object, PropertyPath)));
			}
			return FText::GetEmpty();
		}
		
		bool IsValueReadOnly() const
		{
			return FTedsObjectPropertyValue::IsReadOnly(ResolveSourceObject(), PropertyPath) ||
				(DataStorage && DataStorage->HasColumns<FSpreadsheetCellReadOnlyTag>(WidgetRow));
		}
		
		void HandleTextCommitted(const FText& NewText, ETextCommit::Type CommitType)
		{
			if (CommitType != ETextCommit::OnCleared &&
				FTedsObjectPropertyValue::SetText(ResolveSourceObject(), PropertyPath, NewText.ToString(), IsFieldWritable) &&
				OnValueCommitted.IsBound())
			{
				// Deferred, as the refresh rebuilds this cell while it's still handling its own commit
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
					[Callback = OnValueCommitted](float) { Callback.ExecuteIfBound(); return false; }), 0.0f);
			}
		}
		
		ICoreProvider* DataStorage = nullptr;
		RowHandle DataRow = InvalidRowHandle;
		RowHandle WidgetRow = InvalidRowHandle;
		FName SourceToken;
		TArray<FName> PropertyPath;
		FTedsGetPropertySources GetPropertySources;
		FTedsIsStructFieldWritable IsFieldWritable;
		FSimpleDelegate OnValueCommitted;
	};
}

template<>
struct TWidgetTypeTraits<UE::Editor::DataStorage::ObjectPropertyCell::Private::STedsObjectPropertyTextCell>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

FTedsObjectPropertyCellWidgetConstructor::FTedsObjectPropertyCellWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

FTedsObjectPropertyCellWidgetConstructor::FTedsObjectPropertyCellWidgetConstructor(FName InSourceToken,
	const TArray<FName>& InPropertyPath, const FText& InDisplayName, const FTedsGetPropertySources& InGetPropertySources,
	const FSimpleDelegate& InOnRequestRefresh, const UE::Editor::DataStorage::IUiProvider::FPurposeInfo& InPropertyCellPurpose,
	const UE::Editor::DataStorage::FTedsIsStructFieldWritable& InIsFieldWritable)
	: FSimpleWidgetConstructor(StaticStruct())
	, SourceToken(InSourceToken)
	, PropertyPath(InPropertyPath)
	, DisplayName(InDisplayName)
	, GetPropertySources(InGetPropertySources)
	, OnRequestRefresh(InOnRequestRefresh)
	, PropertyCellPurpose(InPropertyCellPurpose)
	, IsFieldWritable(InIsFieldWritable)
{
}

FText FTedsObjectPropertyCellWidgetConstructor::CreateWidgetDisplayNameText(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::RowHandle Row) const
{
	return DisplayName;
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>>
FTedsObjectPropertyCellWidgetConstructor::ConstructColumnSorters(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage::ObjectPropertyCell::Private;
	return { MakeShared<FObjectPropertySorter>(SourceToken, PropertyPath, DisplayName, GetPropertySources) };
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>>
FTedsObjectPropertyCellWidgetConstructor::ConstructColumnSearchers(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage::ObjectPropertyCell::Private;
	return { MakeShared<FObjectPropertySearcher>(SourceToken, PropertyPath, GetPropertySources) };
}

TSharedPtr<SWidget> FTedsObjectPropertyCellWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::ObjectPropertyCell::Private;
	
	if (DataStorage && DataStorageUi)
	{
		UObject* Object = FTedsObjectPropertyValue::ResolveSourceObject(GetPropertySources, *DataStorage, TargetRow, SourceToken);
		if (const FProperty* Property = FTedsObjectPropertyValue::GetLeafProperty(Object, PropertyPath))
		{
			UE::Editor::PropertyEditor::FTedsPropertyNode PropertyNode =
				UE::Editor::PropertyEditor::BuildTedsPropertyNode(Object, PropertyPath, OnRequestRefresh);
			if (PropertyNode.IsValid() && PropertyNode.Handle)
			{
				const RowHandle PurposeRow = DataStorageUi->FindPurpose(PropertyCellPurpose.GeneratePurposeID());
				const TArray<FName> LocalPropertyPath = PropertyPath;
				const FName LocalSourceToken = SourceToken;
				const FTedsGetPropertySources LocalGetPropertySources = GetPropertySources;

				auto ConfigureWidgetRow = [DataStorage, PropertyNode, WidgetRow, TargetRow, LocalGetPropertySources, LocalSourceToken, LocalPropertyPath](
					const FTypedElementWidgetConstructor&, RowHandle ConstructedWidgetRow, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
				{
					DataStorage->AddColumn(ConstructedWidgetRow, FPropertyHandleWidgetColumn{ .PropertyHandle = PropertyNode.Handle });
					DataStorage->AddColumn(ConstructedWidgetRow, FTedsPropertyRootNodeColumn{ .RootNode = PropertyNode.RootNode });
					DataStorage->AddColumn(ConstructedWidgetRow, FTedsPropertyHandleOwnerColumn{ .Handle = PropertyNode.Handle });
					DataStorage->AddColumn(ConstructedWidgetRow, FTedsPropertyUtilitiesColumn{ .Utilities = PropertyNode.Utilities });
					if (PropertyNode.OnRequestRefresh)
					{
						DataStorage->AddColumn(ConstructedWidgetRow, FTedsPropertyRefreshDelegateColumn{ .OnRequestRefresh = PropertyNode.OnRequestRefresh });
					}
					if (!DataStorage->IsRowAvailable(WidgetRow))
					{
						return;
					}
					
					DataStorage->AddColumn(WidgetRow, FWidgetEnterEditModeColumn{
						.OnEnterEditMode = MakeShared<FSimpleDelegate>(FSimpleDelegate::CreateLambda(
							[ConstructedWidgetRow, WidgetRow, TargetRow, LocalGetPropertySources, LocalSourceToken, LocalPropertyPath]()
						{
							ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
							if (Storage && !Storage->HasColumns<FSpreadsheetCellReadOnlyTag>(WidgetRow))
							{
								UObject* Object = FTedsObjectPropertyValue::ResolveSourceObject(LocalGetPropertySources, *Storage, TargetRow, LocalSourceToken);
								if (!FTedsObjectPropertyValue::IsEditingBlocked(Object, LocalPropertyPath))
								{
									if (const FWidgetEnterEditModeColumn* WrappedEditColumn = Storage->GetColumn<FWidgetEnterEditModeColumn>(ConstructedWidgetRow))
									{
										if (WrappedEditColumn->OnEnterEditMode && WrappedEditColumn->OnEnterEditMode->IsBound())
										{
											WrappedEditColumn->OnEnterEditMode->Execute();
										}
									}
								}
							}
						}))
					});
				};

				if (TSharedPtr<SWidget> CellWidget = DataStorageUi->ConstructWidget(PurposeRow, IUiProvider::EMatchApproach::LongestMatch,
					PropertyNode.GetRowHandle(), Arguments, ConfigureWidgetRow))
				{
					CellWidget->SetEnabled(TAttribute<bool>::CreateLambda([WeakObject = TWeakObjectPtr<UObject>(Object), 
						LocalPropertyPath = PropertyPath, bReadOnlyCell = DataStorage->HasColumns<FSpreadsheetCellReadOnlyTag>(WidgetRow)]()
						{
							return !bReadOnlyCell && WeakObject.IsValid() 
								&& !FTedsObjectPropertyValue::IsEditingBlocked(WeakObject.Get(), LocalPropertyPath);
						}));
					return CellWidget;
				}
			}
		}
	}
	
	TSharedRef<SWidget> ValueWidget = SNew(STedsObjectPropertyTextCell)
		.DataStorage(DataStorage)
		.DataRow(TargetRow)
		.WidgetRow(WidgetRow)
		.SourceToken(SourceToken)
		.PropertyPath(PropertyPath)
		.GetPropertySources(GetPropertySources)
		.IsFieldWritable(IsFieldWritable)
		.OnValueCommitted(OnRequestRefresh);

	return ValueWidget;
}

FTedsPinnedPropertyHeaderWidgetConstructor::FTedsPinnedPropertyHeaderWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

FTedsPinnedPropertyHeaderWidgetConstructor::FTedsPinnedPropertyHeaderWidgetConstructor(
	const FText& InDisplayName, const FText& InToolTipText)
	: FSimpleWidgetConstructor(StaticStruct())
	, DisplayName(InDisplayName)
	, ToolTipText(InToolTipText)
{
}

TSharedPtr<SWidget> FTedsPinnedPropertyHeaderWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return SNew(STextBlock)
		.Text(DisplayName)
		.ToolTipText(ToolTipText);
}

#undef LOCTEXT_NAMESPACE
