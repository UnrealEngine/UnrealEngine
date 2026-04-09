// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolableTimelineKeyContextMenu.h"
#include "Framework/Commands/GenericCommands.h"
#include "IKeyArea.h"
#include "ISequencer.h"
#include "ISequencerChannelInterface.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "SequencerContextMenus.h"
#include "SequencerToolMenuContext.h"
#include "SKeyEditInterface.h"
#include "ToolableTimeline/MouseInputData.h"
#include "Widgets/SNullWidget.h"

#define LOCTEXT_NAMESPACE "ToolableTimelineKeyContextMenu"

namespace UE::Sequencer::ToolableTimeline
{

namespace KeyContextMenu
{
	void CreateKeyStructForSelection(TWeakPtr<ISequencer> InWeakSequencer
		, TSharedPtr<FStructOnScope>& OutKeyStruct, TWeakObjectPtr<UMovieSceneSection>& OutKeyStructSection)
	{
		using namespace UE::Sequencer;

		const TSharedPtr<ISequencer> Sequencer = InWeakSequencer.Pin();
		if (!Sequencer.IsValid())
		{
			return;
		}

		const FKeySelection& SelectedKeys = Sequencer->GetViewModel()->GetSelection()->KeySelection;

		if (SelectedKeys.Num() == 1)
		{
			for (const FKeyHandle Key : SelectedKeys)
			{
				if (const TSharedPtr<FChannelModel> Channel = SelectedKeys.GetModelForKey(Key))
				{
					OutKeyStruct = Channel->GetKeyArea()->GetKeyStruct(Key);
					OutKeyStructSection = Channel->GetSection();
					return;
				}
			}
		}
		else
		{
			TArray<FKeyHandle> KeyHandles;
			UMovieSceneSection* CommonSection = nullptr;

			for (const FKeyHandle Key : SelectedKeys)
			{
				if (const TSharedPtr<FChannelModel> Channel = SelectedKeys.GetModelForKey(Key))
				{
					KeyHandles.Add(Key);

					if (!CommonSection)
					{
						CommonSection = Channel->GetSection();
					}
					else if (CommonSection != Channel->GetSection())
					{
						CommonSection = nullptr;

						return;
					}
				}
			}

			if (CommonSection)
			{
				OutKeyStruct = CommonSection->GetKeyStruct(KeyHandles);
				OutKeyStructSection = CommonSection;
			}
		}
	}

	TMap<FName, TArray<FExtendKeyMenuParams>> BuildSelectedKeyMenuParams(const TSharedRef<FSequencer>& InSequencer)
	{
		using namespace UE::Sequencer;

		TMap<FName, TArray<FExtendKeyMenuParams>> OutChannelParams;
		TMap<FName, TMap<const FMovieSceneChannel*, int32>> ChannelIndicesByType;

		const FKeySelection& SelectedKeys = InSequencer->GetViewModel()->GetSelection()->KeySelection;

		for (FKeyHandle KeyHandle : SelectedKeys)
		{
			const TSharedPtr<FChannelModel> ChannelModel = SelectedKeys.GetModelForKey(KeyHandle);
			if (!ChannelModel.IsValid())
			{
				continue;
			}

			const TSharedPtr<IKeyArea> KeyArea = ChannelModel->GetKeyArea();
			if (!KeyArea.IsValid())
			{
				continue;
			}

			const FMovieSceneChannelHandle ChannelHandle = KeyArea->GetChannel();
			FMovieSceneChannel* const RawChannel = ChannelHandle.Get();
			if (!RawChannel)
			{
				continue;
			}

			const FName ChannelTypeName = ChannelHandle.GetChannelTypeName();

			TArray<FExtendKeyMenuParams>& ParamsArray = OutChannelParams.FindOrAdd(ChannelTypeName);
			TMap<const FMovieSceneChannel*, int32>& IndicesByChannel = ChannelIndicesByType.FindOrAdd(ChannelTypeName);

			if (const int32* ExistingIndex = IndicesByChannel.Find(RawChannel))
			{
				ParamsArray[*ExistingIndex].Handles.Add(KeyHandle);
				continue;
			}

			FExtendKeyMenuParams& Params = ParamsArray.AddDefaulted_GetRef();
			Params.Section = ChannelModel->GetSection();
			Params.WeakOwner = ChannelModel->GetSection();
			Params.Channel = ChannelHandle;
			Params.Handles.Add(KeyHandle);

			IndicesByChannel.Add(RawChannel, ParamsArray.Num() - 1);
		}

		return OutChannelParams;
	}
}

TSharedRef<SWidget> FToolableTimelineKeyContextMenu::GenerateWidget(const FMouseInputData& InMouseInput)
{
	const TSharedPtr<FSequencer> Sequencer = InMouseInput.Timeline->GetSequencer();
	if (!Sequencer.IsValid())
	{
		return SNullWidget::NullWidget;
	}

	const TWeakPtr<FSequencer> WeakSequencer = Sequencer;

	const TSharedPtr<FExtender> MenuExtender = MakeShared<FExtender>();
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/true, Sequencer->GetCommandBindings(), MenuExtender);

	// 1) Properties submenu
	{
		TSharedPtr<FStructOnScope> KeyStruct;
		TWeakObjectPtr<UMovieSceneSection> KeyStructSection;
		KeyContextMenu::CreateKeyStructForSelection(WeakSequencer, KeyStruct, KeyStructSection);

		if (KeyStruct.IsValid())
		{
			MenuBuilder.AddSubMenu(
				LOCTEXT("KeyProperties", "Properties"),
				LOCTEXT("KeyPropertiesTooltip", "Modify the key properties"),
				FNewMenuDelegate::CreateLambda([WeakSequencer](FMenuBuilder& SubMenuBuilder)
				{
					const TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
					if (!Sequencer.IsValid())
					{
						return;
					}

					const TSharedRef<SKeyEditInterface> KeyEditWidget = SNew(SKeyEditInterface, Sequencer.ToSharedRef())
						.EditData_Lambda([WeakSequencer]
							{
								FKeyEditData EditData;
								KeyContextMenu::CreateKeyStructForSelection(WeakSequencer, EditData.KeyStruct, EditData.OwningSection);
								return EditData;
							});
					SubMenuBuilder.AddWidget(KeyEditWidget, FText::GetEmpty(), /*bInNoIndent=*/true);
				}),
				FUIAction(
					FExecuteAction(),
					FCanExecuteAction::CreateLambda([KeyStruct]() { return KeyStruct.IsValid(); })
				),
				NAME_None,
				EUserInterfaceActionType::Button);
		}
	}

	// 2) Register the built-in per-channel key menu extensions using the ACTUAL selected keys.
	//    This is what gives you the built-in curve interpolation section.
	ISequencerModule& SequencerModule = FModuleManager::LoadModuleChecked<ISequencerModule>(TEXT("Sequencer"));

	TMap<FName, TArray<FExtendKeyMenuParams>> ChannelAndHandlesByType = KeyContextMenu::BuildSelectedKeyMenuParams(Sequencer.ToSharedRef());

	for (TPair<FName, TArray<FExtendKeyMenuParams>>& Pair : ChannelAndHandlesByType)
	{
		if (ISequencerChannelInterface* const ChannelInterface = SequencerModule.FindChannelEditorInterface(Pair.Key))
		{
			ChannelInterface->ExtendKeyMenu_Raw(MenuBuilder, MenuExtender, MoveTemp(Pair.Value), Sequencer);
		}
	}

	// 3) Add your own Edit section because you are NOT using FKeyHotspot.
	//    The built-in ToolMenu will not add this section for you in that case.
	MenuBuilder.BeginSection(TEXT("SequencerKeyEdit"), LOCTEXT("EditMenu", "Edit"));
	{
		MenuBuilder.AddMenuEntry(FGenericCommands::Get().Cut);
		MenuBuilder.AddMenuEntry(FGenericCommands::Get().Copy);
		MenuBuilder.AddMenuEntry(FGenericCommands::Get().Duplicate);
	}
	MenuBuilder.EndSection();

	// 4) Stock Keys widget LAST
	//    We add ONLY the generated ToolMenu widget here, not FKeyContextMenu::BuildMenu,
	//    so Properties stays at the top and does not get inserted again.
	{
		if (!UToolMenus::Get()->IsMenuRegistered(TEXT("Sequencer.KeyContextMenu")))
		{
			const TSharedPtr<FExtender> RegistrationExtender = MakeShared<FExtender>();
			FMenuBuilder RegistrationBuilder(true, Sequencer->GetCommandBindings(), RegistrationExtender);
			FKeyContextMenu::BuildMenu(RegistrationBuilder, RegistrationExtender, WeakSequencer);
		}

		USequencerToolMenuContext* ContextObject = NewObject<USequencerToolMenuContext>();
		ContextObject->WeakSequencer = Sequencer;

		FToolMenuContext MenuContext(ContextObject);
		MenuContext.AppendCommandList(Sequencer->GetCommandBindings(ESequencerCommandBindings::Sequencer));
		MenuContext.AddExtender(MenuExtender);

		MenuBuilder.AddWidget(
			UToolMenus::Get()->GenerateWidget(TEXT("Sequencer.KeyContextMenu"), MenuContext),
			FText(),
			true,
			false);
	}

	return MenuBuilder.MakeWidget();
}

} // namespace UE::Sequencer::ToolableTimeline

#undef LOCTEXT_NAMESPACE
