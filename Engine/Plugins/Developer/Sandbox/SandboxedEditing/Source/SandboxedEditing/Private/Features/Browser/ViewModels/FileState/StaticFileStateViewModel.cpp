// Copyright Epic Games, Inc. All Rights Reserved.

#include "StaticFileStateViewModel.h"

namespace UE::SandboxedEditing
{
FStaticFileStateViewModel::FStaticFileStateViewModel(
	TMap<FName, TSharedRef<IFileStateColumnBehavior>> InColumns,
	TArray<TSharedPtr<FFileStateItem>> InItems
	)
	: Columns(MoveTemp(InColumns))
	, Items(MoveTemp(InItems))
{}

TArray<FName> FStaticFileStateViewModel::GetDisplayedColumns() const
{
	TArray<FName> ColumnNames;
	Columns.GenerateKeyArray(ColumnNames);
	return ColumnNames;
}
}
