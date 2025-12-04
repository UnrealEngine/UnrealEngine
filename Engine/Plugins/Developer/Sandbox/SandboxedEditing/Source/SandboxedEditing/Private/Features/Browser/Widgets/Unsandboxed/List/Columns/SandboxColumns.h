// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/Browser/ViewModels/Columns/ColumnInfo.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

namespace UE::SandboxedEditing
{
class FSandboxListItem;

using ISandboxColumnBehavior = IColumnBehavior<TSharedRef<FSandboxListItem>>;
using ISandboxWidgetFactory = IColumnWidgetFactory<TSharedRef<FSandboxListItem>>;
using FSandboxColumnInfo = TColumnInfo<TSharedRef<FSandboxListItem>>;

/** Needed for SLATE_ARGUMENT (the macro is written in such a way that TMap is not parsed correctly). */
using FSandboxColumnFactoryMap = TMap<FName, TSharedRef<ISandboxWidgetFactory>>;

constexpr FLazyName NameSandboxColumn(TEXT("NameSandboxColumn"));
constexpr FLazyName VersionSandboxNameColumn(TEXT("VersionSandboxNameColumn"));
constexpr FLazyName LastModifiedSandboxColumn(TEXT("LastModifiedSandboxColumn"));

/** @return The array of built-in columns. */
TMap<FName, FSandboxColumnInfo> MakeBuiltInColumns();
}
