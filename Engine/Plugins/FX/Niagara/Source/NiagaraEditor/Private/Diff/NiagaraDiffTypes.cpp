// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraDiffTypes.h"

#include "NiagaraEditorModule.h"

FNiagaraDiffEntry::FNiagaraDiffEntry(ENiagaraDiffKind InKind, ENiagaraDiffCategory InCategory, FText InLabel)
	: Kind(InKind)
	, Category(InCategory)
	, Label(MoveTemp(InLabel))
{
}

FNiagaraDiffEntry& FNiagaraDiffEntry::AddChild(ENiagaraDiffKind InKind, ENiagaraDiffCategory InCategory, FText InLabel)
{
	TSharedRef<FNiagaraDiffEntry> Child = MakeShared<FNiagaraDiffEntry>(InKind, InCategory, MoveTemp(InLabel));
	Child->Locator = Locator;
	Children.Add(Child);
	return *Child;
}

FNiagaraDiffEntry& FNiagaraDiffEntry::AddChange(ENiagaraDiffCategory InCategory, FText InLabel, FText InOldValue, FText InNewValue)
{
	FNiagaraDiffEntry& Child = AddChild(ENiagaraDiffKind::Changed, InCategory, MoveTemp(InLabel));
	Child.OldValue = MoveTemp(InOldValue);
	Child.NewValue = MoveTemp(InNewValue);
	return Child;
}

void FNiagaraDiffEntry::AddChild(TSharedRef<FNiagaraDiffEntry> Child)
{
	Children.Add(MoveTemp(Child));
}

void FNiagaraDiffEntry::PruneEmptyContainers()
{
	for (const TSharedRef<FNiagaraDiffEntry>& Child : Children)
	{
		Child->PruneEmptyContainers();
	}
	Children.RemoveAll([](const TSharedRef<FNiagaraDiffEntry>& Child) { return Child->Kind == ENiagaraDiffKind::Container && Child->Children.IsEmpty(); });
}

int32 FNiagaraDiffEntry::CountDifferences(bool bIncludeCosmetic) const
{
	if (bCosmetic && !bIncludeCosmetic)
	{
		return 0;
	}

	int32 Count = Kind == ENiagaraDiffKind::Container ? 0 : 1;
	for (const TSharedRef<FNiagaraDiffEntry>& Child : Children)
	{
		Count += Child->CountDifferences(bIncludeCosmetic);
	}
	return Count;
}

void FNiagaraDiffEntry::DumpToLog(bool bIncludeCosmetic, int32 Depth) const
{
	if (CountDifferences(bIncludeCosmetic) == 0)
	{
		return;
	}

	const FString Indent = FString::ChrN(Depth * 2, TEXT(' '));
	UE_LOGF(LogNiagaraEditor, Display, "%ls%ls", *Indent, *ToDisplayString());
	for (const TSharedRef<FNiagaraDiffEntry>& Child : Children)
	{
		Child->DumpToLog(bIncludeCosmetic, Depth + 1);
	}
}

void FNiagaraDiffEntry::GatherLeafPaths(bool bIncludeCosmetic, TArray<FString>& OutPaths, const FString& ParentPath) const
{
	if (bCosmetic && !bIncludeCosmetic)
	{
		return;
	}

	const FString Path = ParentPath.IsEmpty() ? Label.ToString() : FString::Printf(TEXT("%s > %s"), *ParentPath, *Label.ToString());
	if (Kind != ENiagaraDiffKind::Container)
	{
		FString LeafPath = FString::Printf(TEXT("%s | %s"), LexToString(Kind), *Path);
		if (!OldValue.IsEmpty() || !NewValue.IsEmpty())
		{
			LeafPath += FString::Printf(TEXT(": %s -> %s"), *OldValue.ToString(), *NewValue.ToString());
		}
		OutPaths.Add(MoveTemp(LeafPath));
	}
	for (const TSharedRef<FNiagaraDiffEntry>& Child : Children)
	{
		Child->GatherLeafPaths(bIncludeCosmetic, OutPaths, Path);
	}
}

void FNiagaraDiffEntry::AppendText(bool bIncludeCosmetic, FString& OutText, int32 Depth) const
{
	if (CountDifferences(bIncludeCosmetic) == 0)
	{
		return;
	}

	OutText += FString::ChrN(Depth * 2, TEXT(' '));
	OutText += TEXT("- ");
	if (Kind != ENiagaraDiffKind::Container)
	{
		OutText += FString::Printf(TEXT("[%s] "), LexToString(Kind));
	}
	OutText += Label.ToString();
	if (!OldValue.IsEmpty() || !NewValue.IsEmpty())
	{
		// Multi-line values such as descriptions would otherwise break the list.
		const FString OldText = OldValue.ToString().Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT("\\n"));
		const FString NewText = NewValue.ToString().Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT("\\n"));
		OutText += FString::Printf(TEXT(": %s -> %s"), OldText.IsEmpty() ? TEXT("(none)") : *OldText, NewText.IsEmpty() ? TEXT("(none)") : *NewText);
	}
	if (bCosmetic)
	{
		OutText += TEXT(" (cosmetic)");
	}
	OutText += TEXT("\n");

	for (const TSharedRef<FNiagaraDiffEntry>& Child : Children)
	{
		Child->AppendText(bIncludeCosmetic, OutText, Depth + 1);
	}
}

FString FNiagaraDiffEntry::ToDisplayString() const
{
	FString Result = FString::Printf(TEXT("[%s] %s"), LexToString(Category), *Label.ToString());
	if (Kind != ENiagaraDiffKind::Container)
	{
		Result += FString::Printf(TEXT(" (%s)"), LexToString(Kind));
	}
	if (!OldValue.IsEmpty() || !NewValue.IsEmpty())
	{
		Result += FString::Printf(TEXT(": %s -> %s"), *OldValue.ToString(), *NewValue.ToString());
	}
	if (bCosmetic)
	{
		Result += TEXT(" [cosmetic]");
	}
	return Result;
}

namespace UE::Niagara::Diff
{
	FString BuildTextReport(const FNiagaraDiffEntry& Root, const TCHAR* AssetKind, const FString& OldDescription, const FString& NewDescription, bool bIncludeCosmetic)
	{
		const int32 NumDifferences = Root.CountDifferences(bIncludeCosmetic);
		FString Report = FString::Printf(TEXT("# Niagara %s diff\n\nOld: %s\nNew: %s\n\n%d difference(s)%s\n\n"), AssetKind, *OldDescription, *NewDescription, NumDifferences, bIncludeCosmetic ? TEXT(", including cosmetic") : TEXT(""));
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Root.Children)
		{
			Child->AppendText(bIncludeCosmetic, Report);
		}
		return Report;
	}
}

const TCHAR* LexToString(ENiagaraDiffKind Kind)
{
	switch (Kind)
	{
		case ENiagaraDiffKind::Container:	return TEXT("Container");
		case ENiagaraDiffKind::Added:		return TEXT("Added");
		case ENiagaraDiffKind::Removed:		return TEXT("Removed");
		case ENiagaraDiffKind::Changed:		return TEXT("Changed");
		case ENiagaraDiffKind::Moved:		return TEXT("Moved");
	}
	return TEXT("Unknown");
}

const TCHAR* LexToString(ENiagaraDiffCategory Category)
{
	switch (Category)
	{
		case ENiagaraDiffCategory::Root:			return TEXT("Root");
		case ENiagaraDiffCategory::System:			return TEXT("System");
		case ENiagaraDiffCategory::UserParameter:	return TEXT("UserParameter");
		case ENiagaraDiffCategory::Emitter:			return TEXT("Emitter");
		case ENiagaraDiffCategory::StackGroup:		return TEXT("StackGroup");
		case ENiagaraDiffCategory::Module:			return TEXT("Module");
		case ENiagaraDiffCategory::Input:			return TEXT("Input");
		case ENiagaraDiffCategory::Renderer:		return TEXT("Renderer");
		case ENiagaraDiffCategory::EventHandler:	return TEXT("EventHandler");
		case ENiagaraDiffCategory::SimulationStage:	return TEXT("SimulationStage");
		case ENiagaraDiffCategory::ScratchPad:		return TEXT("ScratchPad");
		case ENiagaraDiffCategory::StatelessModule:	return TEXT("StatelessModule");
		case ENiagaraDiffCategory::Property:		return TEXT("Property");
		case ENiagaraDiffCategory::Script:			return TEXT("Script");
		case ENiagaraDiffCategory::ScriptVersion:	return TEXT("ScriptVersion");
		case ENiagaraDiffCategory::ScriptParameter:	return TEXT("ScriptParameter");
		case ENiagaraDiffCategory::GraphNode:		return TEXT("GraphNode");
		case ENiagaraDiffCategory::GraphPin:		return TEXT("GraphPin");
	}
	return TEXT("Unknown");
}
