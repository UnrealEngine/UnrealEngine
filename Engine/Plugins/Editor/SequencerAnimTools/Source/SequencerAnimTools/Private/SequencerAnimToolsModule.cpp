// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerAnimToolsModule.h"
#include "SequencerAnimEditPivotTool.h"

#include "EditorModeManager.h"
#include "ILevelEditor.h"
#include "LevelEditor.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "InteractiveToolManager.h"
#include "LevelEditorSequencerIntegration.h"

#include "Modules/ModuleManager.h"
#include "MotionTrailTool.h"
#include "Tools/MotionTrailOptions.h"


#include "ToolMenus.h"

#include "CurveEditor.h"
#include "ICurveEditorModule.h"
#include "ICurveEditorToolExtension.h"
#include "IControlRigEditorModule.h"
#include "ISequencer.h"
#include "MVVM/CurveEditorExtension.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "Sequencer/EditModeAnimationUtil.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "Toolkits/AssetEditorToolkit.h"

#include "ISequencerModule.h"
#include "SimpleView/SequencerSimpleViewExtender.h"
#include "TimePosing/TimePosingCommands.h"
#include "TimePosing/TimePosingToggle.h"
#include "TimePosing/CurveEditor/CurveEditorTimePosingToolExtension.h"
#include "TimePosing/Sequencer/STimePosingSequencerOverlay.h"
#include "TimePosing/Sequencer/TimePosingSequencerExtension.h"

#define LOCTEXT_NAMESPACE "FSequencerAnimToolsModule"

namespace UE::AIE::TimePosing::Private
{
	/** Factory used by FCurveEditorModule's registry to create the per-CurveEditor extension. */
	static TUniquePtr<ICurveEditorToolExtension> CreateTimePosingToolExtension(TWeakPtr<FCurveEditor> InCurveEditor)
	{
		return MakeUnique<FCurveEditorTimePosingToolExtension>(InCurveEditor);
	}

	/** Adds the Time Posing menu entry to the curve editor toolbar's "Tools" section. */
	static TSharedRef<FExtender> ExtendCurveEditorToolBarMenu(const TSharedRef<FUICommandList> CommandList)
	{
		TSharedRef<FExtender> Extender = MakeShared<FExtender>();
		Extender->AddMenuExtension(
			TEXT("Tools"),
			EExtensionHook::After,
			CommandList,
			FMenuExtensionDelegate::CreateLambda([](FMenuBuilder& MenuBuilder)
			{
				MenuBuilder.AddMenuEntry(FTimePosingCommands::Get().ActivateTimePosingTool);
			}));
		return Extender;
	}

	/** Toolbar contribution invoked by FControlRigEditModeToolkit::BuildToolBar via the AnimToolsExtension hook. */
	static void FillToolbar(FToolBarBuilder& InBuilder)
	{
		InBuilder.AddToolBarButton(
			FUIAction(
				FExecuteAction::CreateStatic(&ToggleActiveSequencerTimePosing),
				FCanExecuteAction::CreateStatic(&CanToggleActiveSequencerTimePosing),
				FIsActionChecked::CreateStatic(&IsActiveSequencerTimePosingActive)),
			NAME_None,
			LOCTEXT("TimePosingButton", "Time Posing"),
			LOCTEXT("TimePosingButtonTooltip", "Toggle the Time Posing tool"),
			FSlateIcon(TEXT("ControlRigEditorStyle"), TEXT("ControlRig.TweenTool")),
			EUserInterfaceActionType::ToggleButton);
	}

	/** Adds FTimePosingSequencerExtension to every newly-created Sequencer view model. */
	static void RegisterTimePosingExtension(TSharedRef<::UE::Sequencer::FSequencerEditorViewModel> InViewModel)
	{
		InViewModel->AddDynamicExtension<FTimePosingSequencerExtension>();
	}

	/** Creates STimePosingSequencerOverlay for SSequencer's section-area overlay container. */
	static TSharedPtr<SWidget> CreateTimePosingSequencerOverlay(TSharedRef<ISequencer> InSequencer)
	{
		return SNew(STimePosingSequencerOverlay)
			.WeakSequencer(TWeakPtr<ISequencer>(InSequencer));
	}
}

namespace UE
{
namespace SequencerAnimTools
{

void FSequencerAnimToolsModule::StartupModule()
{
	UMotionTrailToolOptions* MotionTrailOptions = GetMutableDefault<UMotionTrailToolOptions>();
	if (MotionTrailOptions)
	{
		MotionTrailOptions->OnDisplayPropertyChanged.AddRaw(this, &FSequencerAnimToolsModule::OnMotionTralOptionChanged);
	}
	FEditPivotCommands::Register();
	FMotionTrailCommands::Register();




	// Time Posing: register commands, the per-Sequencer MVVM extension, the curve editor adapter,
	// and the ControlRig toolbar contribution.
	UE::AIE::TimePosing::FTimePosingCommands::Register();

	TimePosingViewModelExtensionHandle = ::UE::Sequencer::FSequencerEditorViewModel::OnRegisterDynamicExtensions()
		.AddStatic(&::UE::AIE::TimePosing::Private::RegisterTimePosingExtension);

	ISequencerModule& SequencerModule = FModuleManager::LoadModuleChecked<ISequencerModule>(TEXT("Sequencer"));
	TimePosingSequencerOverlayHandle = SequencerModule.RegisterSequencerOverlayWidget(
		FOnCreateSequencerOverlayWidget::CreateStatic(&::UE::AIE::TimePosing::Private::CreateTimePosingSequencerOverlay));

	// Reuse the same widget for the SimpleView timeline - both query their owning Sequencer for the
	// view range so paint adapts to whichever host shows them.
	TimePosingSimpleViewOverlayHandle = ::UE::Sequencer::SimpleView::FSequencerSimpleViewExtender::RegisterOverlayWidget(
		FOnCreateSimpleViewOverlayWidget::CreateStatic(&::UE::AIE::TimePosing::Private::CreateTimePosingSequencerOverlay));

	ICurveEditorModule& CurveEditorModule = FModuleManager::LoadModuleChecked<ICurveEditorModule>(TEXT("CurveEditor"));
	TimePosingCurveEditorToolHandle = CurveEditorModule.RegisterToolExtension(
		FOnCreateCurveEditorToolExtension::CreateStatic(&::UE::AIE::TimePosing::Private::CreateTimePosingToolExtension));

	{
		ICurveEditorModule::FCurveEditorMenuExtender MenuExtender = ICurveEditorModule::FCurveEditorMenuExtender::CreateStatic(&::UE::AIE::TimePosing::Private::ExtendCurveEditorToolBarMenu);
		TimePosingCurveEditorMenuExtenderHandle = MenuExtender.GetHandle();
		CurveEditorModule.GetAllToolBarMenuExtenders().Add(MoveTemp(MenuExtender));
	}

	TimePosingToolBarExtender = MakeShared<FExtender>();
	TimePosingToolBarExtender->AddToolBarExtension(
		TEXT("AnimToolsExtension"),
		EExtensionHook::After,
		/*CommandList=*/ nullptr,
		FToolBarExtensionDelegate::CreateStatic(&::UE::AIE::TimePosing::Private::FillToolbar));

	// SequencerAnimTools loads at Default phase but ControlRigEditor loads at PostEngineInit, so
	// the module pointer is typically null here. Try now (in case load order is different) and
	// otherwise wait for it via OnModulesChanged.
	TryRegisterTimePosingToolBarExtender();
	if (!bTimePosingToolBarExtenderRegistered)
	{
		ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddRaw(this, &FSequencerAnimToolsModule::OnModulesChanged);
	}
}

void FSequencerAnimToolsModule::TryRegisterTimePosingToolBarExtender()
{
	if (bTimePosingToolBarExtenderRegistered || !TimePosingToolBarExtender.IsValid())
	{
		return;
	}

	IControlRigEditorModule* ControlRigEditorModule = FModuleManager::GetModulePtr<IControlRigEditorModule>(TEXT("ControlRigEditor"));
	if (!ControlRigEditorModule)
	{
		return;
	}

	const TSharedPtr<FExtensibilityManager> Manager = ControlRigEditorModule->GetEditModeToolbarExtensibilityManager();
	if (!Manager.IsValid())
	{
		return;
	}

	Manager->AddExtender(TimePosingToolBarExtender);
	bTimePosingToolBarExtenderRegistered = true;
}

void FSequencerAnimToolsModule::OnModulesChanged(FName ModuleName, EModuleChangeReason ChangeReason)
{
	if (ChangeReason != EModuleChangeReason::ModuleLoaded || ModuleName != TEXT("ControlRigEditor"))
	{
		return;
	}

	TryRegisterTimePosingToolBarExtender();

	if (bTimePosingToolBarExtenderRegistered && ModulesChangedHandle.IsValid())
	{
		FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
		ModulesChangedHandle.Reset();
	}
}

void FSequencerAnimToolsModule::ShutdownModule()
{
	/* can't do this for some reason the object is already dead (but not nullptr so can't check)
	UMotionTrailToolOptions* MotionTrailOptions = GetMutableDefault<UMotionTrailToolOptions>();
	if (MotionTrailOptions)
	{
		MotionTrailOptions->OnDisplayPropertyChanged.RemoveAll(this);
	}
	*/
	FEditPivotCommands::Unregister();
	FMotionTrailCommands::Unregister();




	// Time Posing teardown - reverse of StartupModule.
	if (ModulesChangedHandle.IsValid())
	{
		FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
		ModulesChangedHandle.Reset();
	}

	if (TimePosingToolBarExtender.IsValid())
	{
		if (bTimePosingToolBarExtenderRegistered)
		{
			if (IControlRigEditorModule* ControlRigEditorModule = FModuleManager::GetModulePtr<IControlRigEditorModule>(TEXT("ControlRigEditor")))
			{
				if (const TSharedPtr<FExtensibilityManager> Manager = ControlRigEditorModule->GetEditModeToolbarExtensibilityManager())
				{
					Manager->RemoveExtender(TimePosingToolBarExtender);
				}
			}
		}
		TimePosingToolBarExtender.Reset();
		bTimePosingToolBarExtenderRegistered = false;
	}

	if (ICurveEditorModule* CurveEditorModule = FModuleManager::GetModulePtr<ICurveEditorModule>(TEXT("CurveEditor")))
	{
		if (TimePosingCurveEditorToolHandle.IsValid())
		{
			CurveEditorModule->UnregisterToolExtension(TimePosingCurveEditorToolHandle);
			TimePosingCurveEditorToolHandle.Reset();
		}

		if (TimePosingCurveEditorMenuExtenderHandle.IsValid())
		{
			const FDelegateHandle HandleToRemove = TimePosingCurveEditorMenuExtenderHandle;
			CurveEditorModule->GetAllToolBarMenuExtenders().RemoveAll(
				[HandleToRemove](const ICurveEditorModule::FCurveEditorMenuExtender& Existing)
				{
					return Existing.GetHandle() == HandleToRemove;
				});
			TimePosingCurveEditorMenuExtenderHandle.Reset();
		}
	}

	if (TimePosingViewModelExtensionHandle.IsValid())
	{
		::UE::Sequencer::FSequencerEditorViewModel::OnRegisterDynamicExtensions().Remove(TimePosingViewModelExtensionHandle);
		TimePosingViewModelExtensionHandle.Reset();
	}

	if (TimePosingSequencerOverlayHandle.IsValid())
	{
		if (ISequencerModule* SequencerModule = FModuleManager::GetModulePtr<ISequencerModule>(TEXT("Sequencer")))
		{
			SequencerModule->UnRegisterSequencerOverlayWidget(TimePosingSequencerOverlayHandle);
		}
		TimePosingSequencerOverlayHandle.Reset();
	}

	if (TimePosingSimpleViewOverlayHandle.IsValid())
	{
		::UE::Sequencer::SimpleView::FSequencerSimpleViewExtender::UnregisterOverlayWidget(TimePosingSimpleViewOverlayHandle);
		TimePosingSimpleViewOverlayHandle.Reset();
	}

	UE::AIE::TimePosing::FTimePosingCommands::Unregister();
}

void FSequencerAnimToolsModule::OnMotionTralOptionChanged(FName PropertyName)
{
	FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	UMotionTrailToolOptions* MotionTrailOptions = GetMutableDefault<UMotionTrailToolOptions>();
	if (MotionTrailOptions && LevelEditorModule)
	{
		TWeakPtr<ILevelEditor> LevelEditorPtr = LevelEditorModule->GetLevelEditorInstance();
		if (PropertyName == FName("bShowTrails") && LevelEditorPtr.IsValid())
		{
			static bool bIsChangingTrail = false;

			if (bIsChangingTrail == false)
			{
				bIsChangingTrail = true;
				if (FLevelEditorSequencerIntegration::Get().GetSequencers().Num() > 0)
				{
					if (MotionTrailOptions->bShowTrails)
					{
						LevelEditorPtr.Pin()->GetEditorModeManager().GetInteractiveToolsContext()->ToolManager->SelectActiveToolType(EToolSide::Left, TEXT("SequencerMotionTrail"));
						LevelEditorPtr.Pin()->GetEditorModeManager().GetInteractiveToolsContext()->ToolManager->ActivateTool(EToolSide::Left);
					}
					else
					{
						if (Cast<UMotionTrailTool>(LevelEditorPtr.Pin()->GetEditorModeManager().GetInteractiveToolsContext()->ToolManager->ActiveLeftTool))
						{
							LevelEditorPtr.Pin()->GetEditorModeManager().GetInteractiveToolsContext()->ToolManager->DeactivateTool(EToolSide::Left, EToolShutdownType::Completed);
						}
					}

				}
				else
				{
					MotionTrailOptions->bShowTrails = false;
				}
				bIsChangingTrail = false;
			}
		}
	}
}

} // namespace SequencerAnimTools
} // namespace UE

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(UE::SequencerAnimTools::FSequencerAnimToolsModule, SequencerAnimTools)
