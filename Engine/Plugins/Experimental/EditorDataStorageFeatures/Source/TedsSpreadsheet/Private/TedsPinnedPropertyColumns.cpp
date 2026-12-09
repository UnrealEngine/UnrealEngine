// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsPinnedPropertyColumns.h"

#include "Containers/Set.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "PropertyPath.h"
#include "TedsObjectPropertyCellWidget.h"
#include "TedsObjectPropertyValue.h"
#include "TedsTableViewerColumn.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "TedsPinnedPropertyColumns"

FName FTedsPropertyColumnInfo::GetColumnId() const
{
	TStringBuilder<128> Builder;

	if (!SourceToken.IsNone())
	{
		SourceToken.AppendString(Builder);
		Builder.AppendChar(TEXT(':'));
	}

	for (int32 Index = 0; Index < PropertyPath.Num(); ++Index)
	{
		if (Index > 0)
		{
			Builder.AppendChar(TEXT('.'));
		}
		PropertyPath[Index].AppendString(Builder);
	}

	return FName(Builder.ToString());
}

bool FTedsPropertyColumnInfo::operator==(const FTedsPropertyColumnInfo& Other) const
{
	return SourceToken == Other.SourceToken && PropertyPath == Other.PropertyPath;
}

void FTedsPinnedPropertyColumns::SetPropertySourcesDelegate(FTedsGetPropertySources InDelegate)
{
	PropertySourcesDelegate = MoveTemp(InDelegate);
	Reset();
}

void FTedsPinnedPropertyColumns::SetRequestRefreshDelegate(FSimpleDelegate InDelegate)
{
	RequestRefreshDelegate = MoveTemp(InDelegate);
}

void FTedsPinnedPropertyColumns::SetPropertyCellPurpose(UE::Editor::DataStorage::IUiProvider::FPurposeInfo InPurpose)
{
	if (PropertyCellPurpose.GeneratePurposeID() != InPurpose.GeneratePurposeID())
	{
		PropertyCellPurpose = MoveTemp(InPurpose);
		PinnedColumnsChangedEvent.Broadcast();
	}
}

void FTedsPinnedPropertyColumns::SetIsPropertyVisibleDelegate(FTedsIsPropertyVisible InDelegate)
{
	IsPropertyVisibleDelegate = MoveTemp(InDelegate);
}

bool FTedsPinnedPropertyColumns::IsPropertyVisible(const FTedsPropertySource& Source, const FProperty& Property, 
	TConstArrayView<const FProperty*> ParentProperties) const
{
	return !IsPropertyVisibleDelegate.IsBound() || IsPropertyVisibleDelegate.Execute(Source, Property, ParentProperties);
}

void FTedsPinnedPropertyColumns::GetPropertySources(const UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::RowHandle Row, TArray<FTedsPropertySource>& OutSources) const
{
	ResolvePropertySources(PropertySourcesDelegate, DataStorage, Row, OutSources);
}

void FTedsPinnedPropertyColumns::ResolvePropertySources(const FTedsGetPropertySources& Delegate,
	const UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle Row,
	TArray<FTedsPropertySource>& OutSources)
{
	OutSources.Reset();
	if (Delegate.IsBound())
	{
		Delegate.Execute(DataStorage, Row, OutSources);
 	}
	else
	{
		GetRowObjectPropertySources(DataStorage, Row, OutSources);
	}
}

void FTedsPinnedPropertyColumns::GetRowObjectPropertySources(const UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::RowHandle Row, TArray<FTedsPropertySource>& OutSources)
{
	if (DataStorage.IsRowAssigned(Row))
	{
		if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage.GetColumn<FTypedElementUObjectColumn>(Row))
		{
			if (UObject* RowObject = ObjectColumn->Object.Get())
			{
				OutSources.Add(FTedsPropertySource{ .Token = NAME_None, .Label = FText::GetEmpty(), .Object = RowObject });
			}
		}
	}
}

TArray<FTedsPropertySourceGroup> FTedsPinnedPropertyColumns::GroupPropertySourcesByToken(
	const UE::Editor::DataStorage::ICoreProvider& DataStorage, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows,
	int32* OutContributingRowCount) const
{
	TArray<FTedsPropertySourceGroup> Groups;
	TMap<FName, int32> IndexByToken;
	TArray<int32> RowCountByGroup;
	TArray<TSet<TWeakObjectPtr<UObject>>> SeenObjectsByGroup;
	int32 ContributingRowCount = 0;
	
	TArray<FTedsPropertySource> Sources;
	TSet<FName> TokensThisRow;
	
	for (const UE::Editor::DataStorage::RowHandle Row : Rows)
	{
		GetPropertySources(DataStorage, Row, Sources);
		TokensThisRow.Reset();
		
		for (const FTedsPropertySource& Source : Sources)
		{
			if (!Source.Object.IsValid())
			{
				continue;
			}
			
			const int32* ExistingIndex = IndexByToken.Find(Source.Token);
			if (!ExistingIndex)
			{
				const int32 NewIndex = Groups.Add(FTedsPropertySourceGroup{ .Token = Source.Token, .Label = Source.Label });
				RowCountByGroup.Add(0);
				SeenObjectsByGroup.AddDefaulted();
				ExistingIndex = &IndexByToken.Add(Source.Token, NewIndex);
			}
			
			bool bAlreadySeen = false;
			SeenObjectsByGroup[*ExistingIndex].Add(Source.Object, &bAlreadySeen);
			if (!bAlreadySeen)
			{
				Groups[*ExistingIndex].Objects.Add(Source.Object);
			}
			
			// Counted per row, not per object, so two rows sharing one object still count as two.
			if (!TokensThisRow.Contains(Source.Token))
			{
				TokensThisRow.Add(Source.Token);
				++RowCountByGroup[*ExistingIndex];
			}
		}
		
		if (!TokensThisRow.IsEmpty())
		{
			++ContributingRowCount;
		}
	}
	
	// A token every contributing row offered
	if (ContributingRowCount > 1)
	{
		for (int32 Index = Groups.Num() - 1; Index >= 0; --Index)
		{
			if (RowCountByGroup[Index] < ContributingRowCount)
			{
				Groups.RemoveAt(Index);
				RowCountByGroup.RemoveAt(Index);
			}
		}
	}
	
	if (OutContributingRowCount)
	{
		*OutContributingRowCount = ContributingRowCount;
	}
	
	return Groups;
}

bool FTedsPinnedPropertyColumns::IsPinned(const FTedsPropertyColumnInfo& Column) const
{
	return Columns.Contains(Column);
}

void FTedsPinnedPropertyColumns::Pin(FTedsPropertyColumnInfo Column)
{
	if (!Column.PropertyPath.IsEmpty() && !IsPinned(Column))
	{
		Columns.Add(MoveTemp(Column));
		PinnedColumnsChangedEvent.Broadcast();
	}
}

void FTedsPinnedPropertyColumns::Unpin(const FTedsPropertyColumnInfo& Column)
{
	if (Columns.Remove(Column) > 0)
	{
		PinnedColumnsChangedEvent.Broadcast();
	}
}

void FTedsPinnedPropertyColumns::Toggle(FTedsPropertyColumnInfo Column)
{
	if (IsPinned(Column))
	{
		Unpin(Column);
	}
	else
	{
		Pin(MoveTemp(Column));
	}
}

void FTedsPinnedPropertyColumns::Reset()
{
	if (!Columns.IsEmpty())
	{
		Columns.Reset();
		PinnedColumnsChangedEvent.Broadcast();
	}
}

TArray<TSharedRef<UE::Editor::DataStorage::FTedsTableViewerColumn>> FTedsPinnedPropertyColumns::CreateTableViewerColumns() const
{
	using namespace UE::Editor::DataStorage;
	
	TArray<TSharedRef<FTedsTableViewerColumn>> Result;
	Result.Reserve(Columns.Num());

	TWeakPtr<const FTedsPinnedPropertyColumns> WeakSelf = SharedThis(this);
	FTedsIsStructFieldWritable IsFieldWritable =
		[WeakSelf](const UObject* Object, const FProperty& Field, TConstArrayView<const FProperty*> ParentChain)
		{
			const TSharedPtr<const FTedsPinnedPropertyColumns> Self = WeakSelf.Pin();
			return (Self && Self->IsStructFieldWritableDelegate) ? Self->IsStructFieldWritableDelegate(Object, Field, ParentChain) : true;
		};

	UE::Editor::DataStorage::FMetaData MetaData;
	MetaData.AddOrSetMutableData("bPersistManualSort", true);

	for (const FTedsPropertyColumnInfo& Column : Columns)
	{
		IUiProvider::FWidgetConstructorPtr CellConstructor = MakeShared<FTedsObjectPropertyCellWidgetConstructor>(
			Column.SourceToken, Column.PropertyPath, Column.DisplayName, PropertySourcesDelegate, RequestRefreshDelegate,
			PropertyCellPurpose, IsFieldWritable);
		IUiProvider::FWidgetConstructorPtr HeaderConstructor = MakeShared<FTedsPinnedPropertyHeaderWidgetConstructor>(
			Column.DisplayName, Column.ToolTipText);
		
		Result.Add(MakeShared<FTedsTableViewerColumn>(Column.GetColumnId(), CellConstructor,
			TArray<TWeakObjectPtr<const UScriptStruct>>{}, HeaderConstructor, MetaData));
	}
	
	return Result;
}

TOptional<FTedsPropertyColumnInfo> FTedsPinnedPropertyColumns::MakeColumnFromPropertyPath(FName SourceToken,
	const FText& SourceLabel, const FPropertyPath& Path)
{
	if (!Path.IsValid())
	{
		return {};
	}
	
	const int32 NumProperties = Path.GetNumProperties();
	FTedsPropertyColumnInfo Column;
	Column.SourceToken = SourceToken;
	Column.PropertyPath.Reserve(NumProperties);
	
	TStringBuilder<192> PathBuilder;
	for (int32 Index = 0; Index < NumProperties; ++Index)
	{
		const FPropertyInfo& Info = Path.GetPropertyInfo(Index);
		const FProperty* Property = Info.Property.Get();
		if (!Property || Info.ArrayIndex != INDEX_NONE)
		{
			return {};
		}

		if (Index == NumProperties - 1)
		{
			if (!UE::Editor::DataStorage::FTedsObjectPropertyValue::IsLeafTextEditable(Property))
			{
				return {};
			}
		}
		// ResolvePath can only step through a non-array struct property for anything but the last element
		else if (!Property->IsA<FStructProperty>() || Property->ArrayDim > 1)
		{
			return {};
		}
		
		Column.PropertyPath.Add(Property->GetFName());
		if (Index > 0)
		{
			PathBuilder.Append(TEXT(" > "));
		}
		PathBuilder.Append(Property->GetDisplayNameText().ToString());
	}
	
	const FProperty* LeafProperty = Path.GetLeafMostProperty().Property.Get();
	Column.DisplayName = LeafProperty ? LeafProperty->GetDisplayNameText() : FText::FromName(Column.PropertyPath.Last());
	const FText PathText = FText::FromString(PathBuilder.ToString());
	Column.ToolTipText = SourceLabel.IsEmpty() ? PathText : FText::Format(LOCTEXT("QualifiedColumnName", "{0} | {1}"), SourceLabel, PathText);
	
	return Column;
}

#undef LOCTEXT_NAMESPACE
