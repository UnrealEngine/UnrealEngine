// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimecodeNotifications.h"

#include "CatchupFixedRateCustomTimeStep.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Dialog/SCustomDialog.h"
#include "Engine/Engine.h"
#include "Estimation/IClockedTimeStep.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Modules/ModuleManager.h"
#include "Recorder/TakeRecorderSubsystem.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FHitchlessTimecodeRecordLogic"

namespace UE::TakeRecorder
{
void ShowIncompatibleTimestepNotification(UEngineCustomTimeStep* InTimestep)
{
	if (FSlateApplication::IsInitialized()) // handle headless engine
	{
		FNotificationInfo Notification = LOCTEXT("IncompatibleTimestep.Title", "Hitchless timecode");
		Notification.SubText = FText::Format(
			LOCTEXT("IncompatibleTimestep.SubTextFmt", "Engine timestep {0} does not implement"),
			InTimestep->GetClass()->GetDisplayNameText()
			);
		FSlateNotificationManager::Get().AddNotification(Notification)->SetCompletionState(SNotificationItem::CS_Fail);
	}
}

namespace PickTimestepDialog
{
class FIsClockedTimeStepFilter : public IClassViewerFilter
{
public:
	virtual bool IsClassAllowed(
		const FClassViewerInitializationOptions& InInitOptions,
		const UClass* InClass, TSharedRef< class FClassViewerFilterFuncs > InFilterFuncs
		) override
	{
		return InClass && InClass->IsChildOf<UEngineCustomTimeStep>() && InClass->ImplementsInterface(UClockedTimeStep::StaticClass());
	}

	virtual bool IsUnloadedClassAllowed(
		const FClassViewerInitializationOptions& InInitOptions,
		const TSharedRef<const IUnloadedBlueprintData> InUnloadedClassData,
		TSharedRef<FClassViewerFilterFuncs> InFilterFuncs
		) override
	{
		return false;
	}
};

static TWeakObjectPtr<UClass>& GetTimestepToUseForEditorSession()
{
	static TWeakObjectPtr<UClass> TimestepToUseForEditorSession;
	return TimestepToUseForEditorSession;
}

static TSharedRef<SWidget> MakeClassPicker(UClass*& PickedClass)
{
	FClassViewerInitializationOptions Options;
	Options.InitiallySelectedClass = UCatchupFixedRateCustomTimeStep::StaticClass();
	Options.Mode = EClassViewerMode::ClassPicker;
	Options.NameTypeToDisplay = EClassViewerNameTypeToDisplay::DisplayName;
	Options.bShowNoneOption = false;
	Options.bIsActorsOnly = false;
	Options.bShowUnloadedBlueprints = false;
	Options.ClassFilters.Add(MakeShared<FIsClockedTimeStepFilter>());

	FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
	return ClassViewerModule.CreateClassViewer(
		Options,
		FOnClassPicked::CreateLambda([&PickedClass](UClass* InNewClass)
		{
			PickedClass = InNewClass;
		}));
}

static TSharedRef<SWidget> MakeDialogContent(UClass*& PickedClass, bool& bRememberChoice)
{
	return SNew(SBox)
	.Padding(5, 5)
	.HAlign(HAlign_Fill)
	[
		SNew(SVerticalBox)

		+SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("FixedTimeStep.InstructionMessage",
				"No engine timestep is set up in project settings.\nPlease select a timestep class to use:"
				))
		]

		+SVerticalBox::Slot()
		.Padding(4, 20)
		.AutoHeight()
		.HAlign(HAlign_Fill)
		[
			SNew(SVerticalBox)

			// Class picker, which only shows timesteps implementing IClockedTimeStep
			+SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBorder)[ MakeClassPicker(PickedClass) ]
			]
			
			// Remember checkbox
			+SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0, 4, 20, 0)
			.HAlign(HAlign_Left)
			[
				SNew(SHorizontalBox)

				+SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([&bRememberChoice]{ return bRememberChoice ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([&bRememberChoice](ECheckBoxState NewState){ bRememberChoice = NewState == ECheckBoxState::Checked; })
				]
				
				+SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2, 0)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("FixedTimeStep.Remember", "Use this class for the rest of the editor session."))
				]
			]
		]
		
		+SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("FixedTimeStep.DisableMessage", "To disable this workflow, execute \"TakeRecorder.EnableHitchlessTimecode 0\"."))
		]
	];
}
	
static UClass* AskUserToSelectCustomTimestep()
{
	if (!FSlateApplication::IsInitialized())
	{
		return nullptr;
	}

	if (UClass* ClassFromLastTime = GetTimestepToUseForEditorSession().Get())
	{
		return ClassFromLastTime;
	}

	bool bRememberChoice = true;
	UClass* PickedClass = nullptr;
	
	// This message is only temporary / for testing until we come up with better UX.
	const TSharedRef<SCustomDialog> Message = SNew(SCustomDialog)
		.Title(LOCTEXT("FixedTimeStep.Title", "Fixed timestep required"))
		.Content() [ PickTimestepDialog::MakeDialogContent(PickedClass, bRememberChoice) ]
		.Buttons(
		{
			SCustomDialog::FButton(LOCTEXT("FixedTimeStep.Skip.Title", "Run without hitching correction"))
				.SetToolTipText(LOCTEXT("FixedTimeStep.Skip.Tooltip",
					"Skip hitchless timecode set-up. "
					"If the engine hitches, timecode evaluation will jump by the length of the frame."))
				.SetButtonRole(SCustomDialog::EButtonRole::Cancel),
			SCustomDialog::FButton(LOCTEXT("FixedTimeStep.DisableCVar.Title", "Disable workflow"))
				.SetToolTipText(LOCTEXT("FixedTimeStep.DisableCVar.Tooltip", "Executes TakeRecorder.EnableHitchlessTimecode 0 to disable hitchless setup"))
				.SetOnClicked(FSimpleDelegate::CreateLambda([]
				{
					IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("TakeRecorder.EnableHitchlessTimecode"));
					if (ensure(CVar))
					{
						CVar->Set(false, ECVF_SetByConsole);
					}
				})),
			SCustomDialog::FButton(LOCTEXT("FixedTimeStep.UseDefault.Tooltip", "Use selected class"))
				.SetToolTipText(LOCTEXT("FixedTimeStep.UseDefault.Title", "Uses the selected engine timestep."))
				.SetPrimary(true)
		});
	
	const int32 ButtonIndex = Message->ShowModal();
	const bool bUseSelectedClass = ButtonIndex == 2;
	if (bUseSelectedClass && bRememberChoice)
	{
		GetTimestepToUseForEditorSession() = PickedClass;
	}
	return bUseSelectedClass ? PickedClass : nullptr;
}
}
	
UEngineCustomTimeStep* AskUserToCreateFallbackTimestep()
{
	if (UClass* Class = PickTimestepDialog::AskUserToSelectCustomTimestep())
	{
		UEngineCustomTimeStep* CatchupTimestep = NewObject<UEngineCustomTimeStep>(GetTransientPackage(), Class);
	
		if (UCatchupFixedRateCustomTimeStep* Fixedtimestep = Cast<UCatchupFixedRateCustomTimeStep>(CatchupTimestep))
		{
			Fixedtimestep->FrameRate = GEngine->GetEngineSubsystem<UTakeRecorderSubsystem>()->GetFrameRate();
		}

		return CatchupTimestep;
	}
	
	return nullptr;
}
}

#undef LOCTEXT_NAMESPACE