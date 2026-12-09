// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "Editor/SCommandWithOptionsDetailsView.h"
#include "SDropTarget.h"
#include "UserToolBoxStyle.h"
#include "UserToolBoxSubsystem.h"
#include "UTBBaseCommand.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
SCommandDetailsView::SCommandDetailsView()
{
}

SCommandDetailsView::~SCommandDetailsView()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
}

void SCommandDetailsView::Construct(const FArguments& InArgs)
{
	Command=InArgs._Command.Get();
	OnObjectPropertyModified=InArgs._OnObjectPropertyModified;
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs Args;
	Args.bAllowSearch=true;
	Args.bShowOptions=true;
	Args.bHideSelectionTip=true;
	Args.bShowKeyablePropertiesOption=false;
	Args.bShowObjectLabel=false;
	Args.bUpdatesFromSelection=false;
	
	Args.NameAreaSettings=FDetailsViewArgs::ObjectsUseNameArea;
	CommandDetailsView=PropertyEditorModule.CreateDetailView(Args);
	CommandDetailsView->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda([](const FPropertyAndParent& PropertyAndParent)
	{
		TArray<FName> PropertyNameToHide;
		PropertyNameToHide.Add(GET_MEMBER_NAME_CHECKED(UUTBBaseCommand,Category));
		return !PropertyNameToHide.Contains(PropertyAndParent.Property.GetFName());
	}));

	// Fire OnObjectPropertyModified when a property changes on the command object,
	// regardless of whether the edit happened in the details panel or programmatically
	// (e.g., via the PickAnIcon button in BaseCommandCustomization).
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &SCommandDetailsView::OnCommandPropertyChanged);

	this->ChildSlot
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			CommandDetailsView.ToSharedRef()
		]
	
	];
}

void SCommandDetailsView::OnCommandPropertyChanged(UObject* InObject, FPropertyChangedEvent& InEvent)
{
	UUTBBaseCommand* CurrentCommand = Command.Get();
	if (InObject == CurrentCommand)
	{
		OnObjectPropertyModified.ExecuteIfBound(CurrentCommand);
	}
}

void SCommandDetailsView::SetObject(UUTBBaseCommand* InCommand)
{
	
	CommandDetailsView->SetObject(InCommand);
	Command=InCommand;
}

