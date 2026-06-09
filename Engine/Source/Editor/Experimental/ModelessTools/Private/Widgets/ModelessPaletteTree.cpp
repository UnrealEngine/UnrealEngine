// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/ModelessPaletteTree.h"

#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"

namespace UE::ModelessTools
{

TSharedPtr<FUICommandList> BuildCommandList(const TArray<FModelessPaletteEntry>& Entries)
{
	TSharedPtr<FUICommandList> List = MakeShared<FUICommandList>();
	for (const FModelessPaletteEntry& Entry : Entries)
	{
		if (!Entry.Command.IsValid())
		{
			continue;
		}
		List->MapAction(Entry.Command, Entry.ExecuteAction, Entry.CanExecuteAction);
	}
	return List;
}

} // namespace UE::ModelessTools
