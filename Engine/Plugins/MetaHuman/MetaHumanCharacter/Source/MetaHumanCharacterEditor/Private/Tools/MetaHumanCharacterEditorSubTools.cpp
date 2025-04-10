// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorSubTools.h"

void UMetaHumanCharacterEditorSubToolsProperties::RegisterSubTools(const TMap<TSharedPtr<FUICommandInfo>, TObjectPtr<UInteractiveToolPropertySet>>& InSubTools
	, const TSharedPtr<FUICommandInfo> InDefaultCommand /* = nullptr */)
{
	CommandList = MakeShared<FUICommandList>();
	SubToolsCommands = InSubTools;
	DefaultCommand = InDefaultCommand;

	for (TPair<TSharedPtr<FUICommandInfo>, TObjectPtr<UInteractiveToolPropertySet>>& SubToolsCommandsPair : SubToolsCommands)
	{
		TSharedPtr<FUICommandInfo> Command = SubToolsCommandsPair.Key;
		UInteractiveToolPropertySet* CurrPropertySet = SubToolsCommandsPair.Value;

		// Add the property set object in the tool owner
		GetTypedOuter<UMetaHumanCharacterEditorToolWithSubTools>()->AddToolPropertySource(CurrPropertySet);

		if (OnSetSubToolPropertySetEnabledDelegate.IsBound())
		{
			const bool bEnabled = Command->GetCommandName() == ActiveSubToolName;
			OnSetSubToolPropertySetEnabledDelegate.Execute(CurrPropertySet, bEnabled);
		}

		CommandList->MapAction(Command,
							   FExecuteAction::CreateWeakLambda(this, [this, Command, CurrPropertySet]
							   {
								   ActiveSubToolName = Command->GetCommandName();

								   if (OnSetSubToolPropertySetEnabledDelegate.IsBound())
								   {
									   for (UInteractiveToolPropertySet* PropertySet : GetSubToolsPropertySets())
									   {
										   const bool bIsEnabled = PropertySet == CurrPropertySet;
										   OnSetSubToolPropertySetEnabledDelegate.Execute(PropertySet, PropertySet == CurrPropertySet);
									   }
								   }

							   }),
							   FCanExecuteAction{},
							   FIsActionChecked::CreateWeakLambda(this, [this, Command]
							   {
								   return Command->GetCommandName() == ActiveSubToolName;
							   }));
	}
}

TArray<UInteractiveToolPropertySet*> UMetaHumanCharacterEditorSubToolsProperties::GetSubToolsPropertySets() const
{
	TArray<TObjectPtr<UInteractiveToolPropertySet>> PropertySets;
	SubToolsCommands.GenerateValueArray(PropertySets);
	return PropertySets;
}

TArray<TSharedPtr<FUICommandInfo>> UMetaHumanCharacterEditorSubToolsProperties::GetSubToolCommands() const
{
	TArray<TSharedPtr<FUICommandInfo>> Commands;
	SubToolsCommands.GetKeys(Commands);
	return Commands;
}

TSharedPtr<FUICommandList> UMetaHumanCharacterEditorSubToolsProperties::GetCommandList() const
{
	return CommandList;
}

void UMetaHumanCharacterEditorToolWithSubTools::Setup()
{
	Super::Setup();

	SubTools = NewObject<UMetaHumanCharacterEditorSubToolsProperties>(this);
	SubTools->RestoreProperties(this);

	AddToolPropertySource(SubTools);

	SubTools->OnSetSubToolPropertySetEnabledDelegate.BindUObject(this, &UMetaHumanCharacterEditorToolWithSubTools::SetToolPropertySourceEnabled);
}

void UMetaHumanCharacterEditorToolWithSubTools::Shutdown(EToolShutdownType InShutdownType)
{
	Super::Shutdown(InShutdownType);

	SubTools->SaveProperties(this);
}
