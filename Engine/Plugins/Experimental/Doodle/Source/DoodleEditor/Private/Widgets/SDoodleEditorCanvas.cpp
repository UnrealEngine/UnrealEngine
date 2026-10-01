// Copyright Epic Games, Inc. All Rights Reserved.

#include "SDoodleEditorCanvas.h"
#include "Algo/AnyOf.h"
#include "Containers/Array.h"
#include "Color/DoodleEditorColor.h"
#include "Color/SDoodleEditorColorBar.h"
#include "DoodleEditorCanvasContext.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorSettings.h"
#include "DoodleEditorToolbox.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "DoodleSceneProvider.h"
#include "DoodleSceneProviderRegistry.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Commands/InputChord.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"
#include "Input/Events.h"
#include "SDoodleSlateCanvas.h"
#include "ScopedTransaction.h"
#include "Tools/DoodleSlateToolSettings.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "SDoodleEditorCanvas"

namespace UE::Doodle
{
namespace Private
{
namespace
{

// Determines whether the key event triggers one of the editor commands the canvas lets through, while it consumes every other key
bool IsPassThroughCommandKey(const FKeyEvent& InKeyEvent)
{
	const FGenericCommands& GenericCommands = FGenericCommands::Get();

	const TSharedPtr<FUICommandInfo> PassThroughCommands[] =
	{
		GenericCommands.Undo,
		GenericCommands.Redo,
	};

	const FInputChord Chord(InKeyEvent.GetKey(), InKeyEvent.IsShiftDown(), InKeyEvent.IsControlDown(), InKeyEvent.IsAltDown(), InKeyEvent.IsCommandDown());

	return Algo::AnyOf(PassThroughCommands,
		[&Chord](const TSharedPtr<FUICommandInfo>& InCommand)
		{
			return InCommand->HasActiveChord(Chord);
		});
}

} // Anonymous namespace
} // Private

SEditorCanvas::SEditorCanvas()
	: CommandList(MakeShared<FUICommandList>())
	, Toolbox(MakeShared<FEditorToolbox>())
{
}

SEditorCanvas::~SEditorCanvas()
{
	ConditionallySaveToolSettings();
}

void SEditorCanvas::Construct(const FArguments& InArgs)
{
	if (const UDoodleEditorSettings* const Settings = GetDefault<UDoodleEditorSettings>())
	{
		ToolSettings = Settings->GetLastToolSettings();

		// Clamp opacities
		SetStrokeOpacity(ToolSettings.StrokeOpacity);
		SetFillOpacity(ToolSettings.FillOpacity);
	}

	InitializeToolbox();

	CanvasContext = InArgs._CanvasContext;
	OnRequestExitDelegate = InArgs._OnRequestExit;
	SizeMode = InArgs._SizeMode;

	ScratchSceneObject = NewObject<UDoodleSceneObject>(GetTransientPackageAsObject(), NAME_None, RF_Transactional);
	SceneEntries.Add({ .bScratch = true });

	BindCommands();

	ChildSlot
	[
		// Main Canvas
		SNew(SConstraintCanvas)
		+ SConstraintCanvas::Slot()
		.Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)) // Anchor to full screen
		.Offset(FMargin(0.f))
		[
			SAssignNew(DrawCanvas, SSlateCanvas)
			.VisitScenes(this, &SEditorCanvas::VisitCanvasScenes)
			.SizeMode(SizeMode)
			.OnBeginMoveSelection(FSimpleDelegate::CreateSPLambda(this, [this]
				{
					MoveSelectionTransaction = MakeShared<FScopedTransaction>(LOCTEXT("MoveSelected", "Move Selected"));
				}))
			.OnEndMoveSelection(FSimpleDelegate::CreateSPLambda(this, [this]
				{
					MoveSelectionTransaction.Reset();
				}))
			.OnModifyScenes(this, &SEditorCanvas::ModifyScenes, /*bTransact*/true)
		]
		// Toolbox Overlay
		+ SConstraintCanvas::Slot()
		.Anchors(FAnchors(0.f, 1.f, 1.f, 1.f)) // Anchor to bottom center of the space
		.Alignment(FVector2D(0.5, 1.0)) // Pivot at the bottom center
		.Offset(FMargin(0.f, -16.f, 0.f, 0.f)) // Pad toolbox from bottom edge
		.AutoSize(true)
		.Expose(ToolboxSlot)
		[
			SNew(SBox)
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Center)
			[
				Toolbox->GenerateWidget(CommandList)
			]
		]
	];

	UpdateCanvasBrushStyle();
	ActivateTool(ToolSettings.ToolType);

	FSceneProviderRegistry& SceneProviderRegistry = FSceneProviderRegistry::Get();
	SceneProviderRegistry.OnProvidersChanged().AddSPLambda(this, [this]
		{
			RefreshSceneEntries();
		});
	SceneProviderRegistry.OnSelectionChanged().AddSPLambda(this, [this]
		{
			RefreshSceneEntries();
		});

	RefreshSceneEntries();
}

UObject* SEditorCanvas::FindContextObject(UClass* InContextObjectClass) const
{
	return CanvasContext.IsValid()
		? CanvasContext->FindContextObject(InContextObjectClass)
		: nullptr;
}

UObject* SEditorCanvas::GetProviderScope() const
{
	return CanvasContext.IsValid()
		? CanvasContext->GetProviderScope()
		: nullptr;
}

const FDoodleScene* SEditorCanvas::GetScratchScene() const
{
	return ScratchSceneObject ? &ScratchSceneObject->GetScene() : nullptr;
}

void SEditorCanvas::ModifyScenes(FText InDescription, TFunctionRef<bool(FDoodleScene&)> InFunc, bool bInTransact)
{
	ModifyScenes(SceneEntries, MoveTemp(InDescription), InFunc, bInTransact,
		[this](const FSceneEntry& InEntry)
		{
			return IsSceneActive(InEntry);
		});
}

void SEditorCanvas::ModifyScratchScene(FText InDescription, TFunctionRef<bool(FDoodleScene&)> InFunc, bool bInTransact)
{
	const FSceneEntry ScratchEntry{ .bScratch = true };
	ModifyScenes(MakeArrayView(&ScratchEntry, 1), MoveTemp(InDescription), InFunc, bInTransact,
		[](const FSceneEntry&)
		{
			return true;
		});
}

void SEditorCanvas::ModifyScenes(TConstArrayView<FSceneEntry> InEntries, FText InDesc, TFunctionRef<bool(FDoodleScene&)> InModify, bool bInTransact, TFunctionRef<bool(const FSceneEntry&)> InFilter)
{
	FScopedTransaction Transaction(InDesc, bInTransact);

	bool bModified = false;

	for (const FSceneEntry& SceneEntry : InEntries)
	{
		UDoodleSceneObject* const SceneObject = GetSceneObject(SceneEntry);
		if (!SceneObject || !InFilter(SceneEntry))
		{
			continue;
		}

		SceneObject->Modify();
		bModified |= InModify(SceneObject->GetSceneMutable());
	}

	if (!bModified)
	{
		Transaction.Cancel();
	}
}

void SEditorCanvas::ResetDrawOrder()
{
	if (DrawCanvas.IsValid())
	{
		DrawCanvas->ResetDrawOrder();
	}
}

TSharedPtr<SSlateCanvas> SEditorCanvas::GetDrawCanvas() const
{
	return DrawCanvas;
}

FReply SEditorCanvas::GetDefaultReply() const
{
	// Consume inputs while the canvas is active
	return FReply::Handled();
}

bool SEditorCanvas::SupportsKeyboardFocus() const
{
	return true;
}

FReply SEditorCanvas::OnKeyChar(const FGeometry& InGeometry, const FCharacterEvent& InCharacterEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	if (CommandList->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}

	return Private::IsPassThroughCommandKey(InKeyEvent)
		? FReply::Unhandled()
		: GetDefaultReply();
}

FReply SEditorCanvas::OnAnalogValueChanged(const FGeometry& InGeometry, const FAnalogInputEvent& InAnalogInputEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnTouchGesture(const FGeometry& MyGeometry, const FPointerEvent& GestureEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnTouchMoved(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnTouchEnded(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnTouchForceChanged(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnTouchFirstMove(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorCanvas::OnMotionDetected(const FGeometry& InGeometry, const FMotionEvent& InMotionEvent)
{
	return GetDefaultReply();
}

FString SEditorCanvas::GetReferencerName() const
{
	return TEXT("UE::Doodle::SEditorCanvas");
}

void SEditorCanvas::AddReferencedObjects(FReferenceCollector& InCollector)
{
	InCollector.AddReferencedObject(ScratchSceneObject);
}

void SEditorCanvas::InitializeToolbox()
{
	const FEditorCommands& Commands = FEditorCommands::Get();

	Toolbox->Initialize(SharedThis(this));
	Toolbox->SetColorBar(SNew(SEditorColorBar)
		.InitialColor(ToolSettings.BrushColor)
		.OnColorChanged(this, &SEditorCanvas::OnColorChanged));

	auto WrapWidget = [](TSharedRef<SWidget> InWidget)->TSharedRef<SWidget>
		{
			return SNew(SBox)
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Fill)
				[
					SNew(SBox)
					.WidthOverride(64.f)
					.VAlign(VAlign_Fill)
					.HAlign(HAlign_Fill)
					[
						InWidget
					]
				];
		};

	Toolbox->AddWidgetOverride(Commands.ToolStrokeOpacity, WrapWidget(SNew(SSpinBox<float>)
		.MinSliderValue(0.f)
		.MaxSliderValue(1.f)
		.MinFractionalDigits(2)
		.MaxFractionalDigits(2)
		.PreventThrottling(true)
		.RevertTextOnEscape(true)
		.Value(this, &SEditorCanvas::GetStrokeOpacity)
		.OnValueChanged(this, &SEditorCanvas::SetStrokeOpacity)
		.OnValueCommitted(this, &SEditorCanvas::OnStrokeOpacityCommitted)));

	Toolbox->AddWidgetOverride(Commands.ToolFillOpacity, WrapWidget(SNew(SSpinBox<float>)
		.MinSliderValue(0.f)
		.MaxSliderValue(1.f)
		.MinFractionalDigits(2)
		.MaxFractionalDigits(2)
		.PreventThrottling(true)
		.RevertTextOnEscape(true)
		.Value(this, &SEditorCanvas::GetFillOpacity)
		.OnValueChanged(this, &SEditorCanvas::SetFillOpacity)
		.OnValueCommitted(this, &SEditorCanvas::OnFillOpacityCommitted)));
}

void SEditorCanvas::BindCommands()
{
	const FEditorCommands& Commands = FEditorCommands::Get();
	const FGenericCommands& GenericCommands = FGenericCommands::Get();

	MapToolCommand(Commands.ToolSelect, EDoodleSlateToolType::Select);

	BindAreaDrawToolCommands(Commands);
	BindFreeDrawToolCommands(Commands);
	BindBrushCommands(Commands);

	CommandList->MapAction(Commands.Reset
		, FExecuteAction::CreateSP(this, &SEditorCanvas::ResetScene));

	CommandList->MapAction(Commands.Exit
		, FExecuteAction::CreateSPLambda(this, [this]()
		{
			OnRequestExitDelegate.ExecuteIfBound(SharedThis(this));
		}));

	CommandList->MapAction(GenericCommands.Delete
		, FExecuteAction::CreateSPLambda(this, [this]()
		{
			if (DrawCanvas.IsValid())
			{
				DrawCanvas->RemoveSelectedPrimitives();
			}
		}));
}

void SEditorCanvas::BindAreaDrawToolCommands(const FEditorCommands& InCommands)
{
	MapToolCommand(InCommands.ToolLine     , EDoodleSlateToolType::Line);
	MapToolCommand(InCommands.ToolArrow    , EDoodleSlateToolType::Arrow);
	MapToolCommand(InCommands.ToolEllipse  , EDoodleSlateToolType::Ellipse);
	MapToolCommand(InCommands.ToolRectangle, EDoodleSlateToolType::Rectangle);
	MapToolCommand(InCommands.ToolTriangle , EDoodleSlateToolType::Triangle);

	CommandList->MapAction(InCommands.ToolArrowBidirectional
		, FExecuteAction::CreateSPLambda(this, [this]()
			{
				ToolSettings.bBidirectionalArrow = !ToolSettings.bBidirectionalArrow;
				RequestSaveToolSettings();

				if (IsToolActive(EDoodleSlateToolType::Arrow))
				{
					ReactivateActiveTool();
				}
			})
		, FCanExecuteAction()
		, FIsActionChecked::CreateSPLambda(this, [this]()
			{
				return ToolSettings.bBidirectionalArrow;
			}));
}

void SEditorCanvas::BindFreeDrawToolCommands(const FEditorCommands& InCommands)
{
	MapToolCommand(InCommands.ToolFreeDraw, EDoodleSlateToolType::FreeDraw);
	MapToolCommand(InCommands.ToolLasso   , EDoodleSlateToolType::Lasso);
}

void SEditorCanvas::BindBrushCommands(const FEditorCommands& InCommands)
{
	auto MapBrushSize = [This=this](const TSharedPtr<FUICommandInfo>& InCommand, EDoodleSlateBrushSize InBrushSize)
		{
			This->CommandList->MapAction(InCommand
				, FExecuteAction::CreateSP(This, &SEditorCanvas::SetBrushSize, InBrushSize)
				, FCanExecuteAction()
				, FIsActionChecked::CreateSPLambda(This,
					[This, InBrushSize]()->bool
					{
						return This->ToolSettings.BrushSize == InBrushSize;
					}));
		};

	MapBrushSize(InCommands.BrushSmall , EDoodleSlateBrushSize::Small);
	MapBrushSize(InCommands.BrushMedium, EDoodleSlateBrushSize::Medium);
	MapBrushSize(InCommands.BrushLarge , EDoodleSlateBrushSize::Large);
}

void SEditorCanvas::MapToolCommand(const TSharedPtr<FUICommandInfo>& InCommand, EDoodleSlateToolType InToolType)
{
	CommandList->MapAction(InCommand
		, FExecuteAction::CreateSP(this, &SEditorCanvas::ActivateTool, InToolType)
		, FCanExecuteAction()
		, FIsActionChecked::CreateSP(this, &SEditorCanvas::IsToolActive, InToolType));
}

void SEditorCanvas::ResetScene()
{
	ModifyScenes(LOCTEXT("ClearCanvas", "Clear Canvas"),
		[](FDoodleScene& InScene)
		{
			ResetPrimitives(InScene);
			return true;
		}
		, /*bTransact*/true);
}

void SEditorCanvas::ActivateTool(EDoodleSlateToolType InToolType)
{
	if (IsToolActive(InToolType) || !DrawCanvas.IsValid())
	{
		return;
	}

	const bool bToolTypeChanged = ToolSettings.ToolType != InToolType;

	ActiveToolType = InToolType;
	ToolSettings.ToolType = InToolType;

	DrawCanvas->SetCurrentTool(MakeSlateTool(ToolSettings));
	UpdateToolboxLatestTools();

	if (bToolTypeChanged)
	{
		RequestSaveToolSettings();
	}
}

void SEditorCanvas::ReactivateActiveTool()
{
	if (ActiveToolType.IsSet())
	{
		const EDoodleSlateToolType ToolType = *ActiveToolType;
		ActiveToolType.Reset();
		ActivateTool(ToolType);
	}
}

bool SEditorCanvas::IsToolActive(EDoodleSlateToolType InToolType) const
{
	return ActiveToolType.IsSet() && *ActiveToolType == InToolType;
}

void SEditorCanvas::SetBrushSize(EDoodleSlateBrushSize InBrushSize)
{
	if (ToolSettings.BrushSize != InBrushSize)
	{
		ToolSettings.BrushSize = InBrushSize;
		UpdateCanvasBrushStyle();
		UpdateToolboxLatestTools();
		RequestSaveToolSettings();
	}
}

void SEditorCanvas::OnColorChanged(const FDoodleEditorColor& InColor)
{
	const FLinearColor Color = InColor.GetColor();
	if (!Color.Equals(ToolSettings.BrushColor))
	{
		ToolSettings.BrushColor = Color;
		UpdateCanvasBrushStyle();
		RequestSaveToolSettings();
	}
}

float SEditorCanvas::GetStrokeOpacity() const
{
	return ToolSettings.StrokeOpacity;
}

void SEditorCanvas::SetStrokeOpacity(float InStrokeOpacity)
{
	ToolSettings.StrokeOpacity = FMath::Clamp(InStrokeOpacity, 0.f, 1.f);
}

void SEditorCanvas::OnStrokeOpacityCommitted(float InStrokeOpacity, ETextCommit::Type InCommitType)
{
	SetStrokeOpacity(InStrokeOpacity);
	RequestSaveToolSettings();
	ReactivateActiveTool();
}

float SEditorCanvas::GetFillOpacity() const
{
	return ToolSettings.FillOpacity;
}

void SEditorCanvas::SetFillOpacity(float InFillOpacity)
{
	ToolSettings.FillOpacity = FMath::Clamp(InFillOpacity, 0.f, 1.f);
}

void SEditorCanvas::OnFillOpacityCommitted(float InFillOpacity, ETextCommit::Type InCommitType)
{
	SetFillOpacity(InFillOpacity);
	RequestSaveToolSettings();
	ReactivateActiveTool();
}

void SEditorCanvas::UpdateToolboxLatestTools()
{
	Toolbox->UpdateToolboxLatestTools(CommandList);
}

void SEditorCanvas::UpdateCanvasBrushStyle()
{
	if (DrawCanvas.IsValid())
	{
		DrawCanvas->SetToolBrushStyle(MakeBrushStyle(ToolSettings));
	}
}

void SEditorCanvas::RequestSaveToolSettings()
{
	if (bToolSettingsSaveRequested)
	{
		return;
	}

	bToolSettingsSaveRequested = true;

	RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSPLambda(this,
		[this](double, float)
		{
			ConditionallySaveToolSettings();
			return EActiveTimerReturnType::Stop;
		}));
}

void SEditorCanvas::ConditionallySaveToolSettings()
{
	if (!bToolSettingsSaveRequested)
	{
		return;
	}

	bToolSettingsSaveRequested = false;

	if (UObjectInitialized())
	{
		if (UDoodleEditorSettings* const Settings = GetMutableDefault<UDoodleEditorSettings>())
		{
			// When multiple canvases are opened, the last one to have modified the tool settings wins.
			Settings->SetLastToolSettings(ToolSettings);
		}
	}
}

void SEditorCanvas::RefreshSceneEntries()
{
	TArray<TWeakInterfacePtr<const IDoodleSceneObjectProvider>> Providers;

	FSceneProviderRegistry& SceneProviderRegistry = FSceneProviderRegistry::Get();
	SceneProviderRegistry.ForEachProvider(GetProviderScope(),
		[&Providers](TWeakInterfacePtr<const IDoodleSceneObjectProvider> InProviderWeak)
		{
			Providers.Add(InProviderWeak);
		});

	SceneEntries.RemoveAll(
		[&Providers](const FSceneEntry& InEntry)
		{
			return !InEntry.bScratch && !Providers.Contains(InEntry.ProviderWeak);
		});

	for (const TWeakInterfacePtr<const IDoodleSceneObjectProvider>& ProviderWeak : Providers)
	{
		const bool bAlreadyAdded = SceneEntries.ContainsByPredicate(
			[&ProviderWeak](const FSceneEntry& InEntry)
			{
				return !InEntry.bScratch && InEntry.ProviderWeak == ProviderWeak;
			});

		if (!bAlreadyAdded)
		{
			SceneEntries.Add({ .ProviderWeak = ProviderWeak });
		}
	}

	ActiveProviders.Reset();
	SceneProviderRegistry.ForEachActiveProvider(GetProviderScope(),
		[&ActiveProviders=ActiveProviders](TWeakInterfacePtr<const IDoodleSceneObjectProvider> InProviderWeak)
		{
			ActiveProviders.Add(InProviderWeak);
		});

	if (DrawCanvas.IsValid())
	{
		DrawCanvas->ResetDrawOrder();
	}

	Invalidate(EInvalidateWidgetReason::Paint);
}

void SEditorCanvas::VisitCanvasScenes(TFunctionRef<void(const FSlateCanvasScene&)> InFunc) const
{
	auto VisitScenes = [this, &InFunc](bool bActiveScene)
		{
			for (const FSceneEntry& SceneEntry : SceneEntries)
			{
				const UDoodleSceneObject* const SceneObject = GetSceneObject(SceneEntry);
				if (!SceneObject)
				{
					continue;
				}

				const FSlateCanvasScene CanvasScene =
					{
						.SceneObject = SceneObject,
						.bActive = IsSceneActive(SceneEntry)
					};
				if (CanvasScene.bActive == bActiveScene)
				{
					InFunc(CanvasScene);
				}
			}
		};

	VisitScenes(/*bActiveScene*/false);
	VisitScenes(/*bActiveScene*/true);
}

UDoodleSceneObject* SEditorCanvas::GetSceneObject(const FSceneEntry& InEntry) const
{
	if (InEntry.bScratch)
	{
		return ScratchSceneObject;
	}

	const IDoodleSceneObjectProvider* const Provider = InEntry.ProviderWeak.Get();
	return Provider ? Provider->GetSceneObject() : nullptr;
}

bool SEditorCanvas::IsSceneActive(const FSceneEntry& InEntry) const
{
	// Nothing active means only scratch entry should be active.
	if (ActiveProviders.IsEmpty())
	{
		return InEntry.bScratch;
	}
	return !InEntry.bScratch && ActiveProviders.Contains(InEntry.ProviderWeak);
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
