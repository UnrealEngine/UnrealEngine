// Copyright Epic Games, Inc. All Rights Reserved.

#include "TmvMediaEditorTranscodeUtils.h"

#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectIterator.h"

namespace UE::TmvMediaEditor::Transcode
{
	TArray<UScriptStruct*> GetAllDerivedStruct(const UScriptStruct* InBaseStruct)
	{
		TArray<UScriptStruct*> OutStructs;

		if (InBaseStruct == nullptr)
		{
			return OutStructs;
		}

		OutStructs.Reserve(2);
		
		for (TObjectIterator<UScriptStruct> It; It; ++It)
		{
			UScriptStruct* CurrentStruct = *It;
			if (CurrentStruct != InBaseStruct && CurrentStruct->IsChildOf(InBaseStruct))
			{
				OutStructs.Add(CurrentStruct);	
			}
		}
		return OutStructs;
	}

	TSharedPtr<IStructureDetailsView> CreateStructureDetailView(const TSharedPtr<FStructOnScope>& InStructOnScope)
	{
		FStructureDetailsViewArgs StructureViewArgs;
		StructureViewArgs.bShowObjects = true;
		StructureViewArgs.bShowAssets = true;
		StructureViewArgs.bShowClasses = true;
		StructureViewArgs.bShowInterfaces = true;

		FDetailsViewArgs ViewArgs;
		ViewArgs.bAllowSearch = false;
		ViewArgs.bHideSelectionTip = false;
		ViewArgs.bShowObjectLabel = false;
		ViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

		FPropertyEditorModule& PropertyEditor = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		return PropertyEditor.CreateStructureDetailView(ViewArgs, StructureViewArgs, InStructOnScope);
	}
}