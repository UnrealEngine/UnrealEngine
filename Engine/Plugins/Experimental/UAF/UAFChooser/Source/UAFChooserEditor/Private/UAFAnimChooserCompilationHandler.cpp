// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAnimChooserCompilationHandler.h"

#include "Chooser.h"
#include "UAFAnimChooser.h"
#include "UObject/UObjectGlobals.h"

namespace UE::UAF::ChooserEditor
{

FUAFAnimChooserCompilationHandler::FUAFAnimChooserCompilationHandler(const UObject* InAsset)
	: WeakChooserTable(CastChecked<UUAFAnimChooserTable>(InAsset))
{
	ObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &FUAFAnimChooserCompilationHandler::HandleObjectPropertyChanged);
}

FUAFAnimChooserCompilationHandler::~FUAFAnimChooserCompilationHandler()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectPropertyChangedHandle);
}

void FUAFAnimChooserCompilationHandler::Compile(TSharedRef<Workspace::IWorkspaceEditor> InWorkspaceEditor, UObject* InAsset)
{
	UUAFAnimChooserTable* ChooserTable = Cast<UUAFAnimChooserTable>(InAsset);
	if (ChooserTable == nullptr)
	{
		return;
	}

	ChooserTable->CompileAll(/*bForce*/true);

	bDirtyForRecompilation = false;
	OnCompileStatusChanged().ExecuteIfBound();
}

UE::UAF::Editor::ECompileStatus FUAFAnimChooserCompilationHandler::GetCompileStatus(TSharedRef<Workspace::IWorkspaceEditor> InWorkspaceEditor, const UObject* InAsset) const
{
	const UUAFAnimChooserTable* ChooserTable = Cast<UUAFAnimChooserTable>(InAsset);
	if (ChooserTable == nullptr)
	{
		return UE::UAF::Editor::ECompileStatus::Unknown;
	}

	return bDirtyForRecompilation ? UE::UAF::Editor::ECompileStatus::Dirty : UE::UAF::Editor::ECompileStatus::UpToDate;
}

void FUAFAnimChooserCompilationHandler::HandleObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InPropertyChangedEvent)
{
	if (bDirtyForRecompilation)
	{
		return;
	}
	
	const UChooserTable* ChooserTable = WeakChooserTable.Get();
	if (ChooserTable && InObject)
	{
		if (InObject == ChooserTable || InObject->IsInOuter(ChooserTable))
		{
			bDirtyForRecompilation = true;
			OnCompileStatusChanged().ExecuteIfBound();
		}
	}
}

}
