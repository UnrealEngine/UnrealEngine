// Copyright Epic Games, Inc. All Rights Reserved.

#include "SDoodleEditorCanvas.h"
#include "Containers/Array.h"
#include "Color/DoodleEditorColor.h"
#include "Color/SDoodleEditorColorBar.h"
#include "DoodleEditorCanvasContext.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorToolbox.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "DoodleSceneProvider.h"
#include "DoodleSceneProviderRegistry.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"
#include "SDoodleSlateCanvas.h"
#include "ScopedTransaction.h"
#include "Tools/DoodleSlateAreaDrawTool.h"
#include "Tools/DoodleSlateFreeDrawTool.h"
#include "Tools/DoodleSlateSelectionTool.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "SDoodleEditorCanvas"

namespace UE::Doodle
{
namespace Private
{
namespace
{

const float BrushSizeSmall  = 5.f;
const float BrushSizeMedium = 15.f;
const float BrushSizeLarge  = 30.f;

FName GetToolNameSafe(const TSharedPtr<FUICommandInfo>& InCommand)
{
	return InCommand.IsValid() ? InCommand->GetCommandName() : NAME_None;
}

} // Anonymous namespace
} // Private

SEditorCanvas::SEditorCanvas()
	: CommandList(MakeShared<FUICommandList>())
	, Toolbox(MakeShared<FEditorToolbox>())
{
}

void SEditorCanvas::Construct(const FArguments& InArgs)
{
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

	SetBrushSize(Private::BrushSizeMedium);

	// Activate the tool free draw by default
	CommandList->ExecuteAction(FEditorCommands::Get().ToolFreeDraw.ToSharedRef());

	UpdateCanvasBrushStyle();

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

FReply SEditorCanvas::GetMouseDefaultReply() const
{
	// Consume mouse inputs while the canvas is active
	return FReply::Handled();
}

bool SEditorCanvas::SupportsKeyboardFocus() const
{
	return true;
}

FReply SEditorCanvas::OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	if (CommandList->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SEditorCanvas::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetMouseDefaultReply();
}

FReply SEditorCanvas::OnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetMouseDefaultReply();
}

FReply SEditorCanvas::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetMouseDefaultReply();
}

FReply SEditorCanvas::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetMouseDefaultReply();
}

FReply SEditorCanvas::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return GetMouseDefaultReply();
}

FReply SEditorCanvas::OnTouchGesture(const FGeometry& MyGeometry, const FPointerEvent& GestureEvent)
{
	return GetMouseDefaultReply();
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

	CommandList->MapAction(Commands.ToolSelect
		, FExecuteAction::CreateSP(this, &SEditorCanvas::ActivateSelectTool)
		, FCanExecuteAction()
		, FIsActionChecked::CreateSP(this, &SEditorCanvas::IsSelectionToolActive));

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
	auto MapAreaDrawTool = [This=this](const TSharedPtr<FUICommandInfo>& InCommand, ESlateAreaDrawToolType InType)
		{
			const FName ToolName = Private::GetToolNameSafe(InCommand);
			This->ToolCommands.Add(ToolName, InCommand);
			This->CommandList->MapAction(InCommand
				, FExecuteAction::CreateSP(This, &SEditorCanvas::ActivateAreaDrawTool, ToolName, InType)
				, FCanExecuteAction()
				, FIsActionChecked::CreateSP(This, &SEditorCanvas::IsToolActive, ToolName));
		};

	MapAreaDrawTool(InCommands.ToolLine     , ESlateAreaDrawToolType::Line);
	MapAreaDrawTool(InCommands.ToolArrow    , ESlateAreaDrawToolType::Arrow);
	MapAreaDrawTool(InCommands.ToolEllipse  , ESlateAreaDrawToolType::Ellipse);
	MapAreaDrawTool(InCommands.ToolRectangle, ESlateAreaDrawToolType::Rectangle);
	MapAreaDrawTool(InCommands.ToolTriangle , ESlateAreaDrawToolType::Triangle);

	CommandList->MapAction(InCommands.ToolArrowBidirectional
		, FExecuteAction::CreateSPLambda(this, [this]()
			{
				bBidirectionalArrow = !bBidirectionalArrow;

				if (ActiveToolName == Private::GetToolNameSafe(FEditorCommands::Get().ToolArrow))
				{
					ReactivateActiveTool();
				}
			})
		, FCanExecuteAction()
		, FIsActionChecked::CreateSPLambda(this, [this]()
			{
				return bBidirectionalArrow;
			}));
}

void SEditorCanvas::BindFreeDrawToolCommands(const FEditorCommands& InCommands)
{
	auto MapFreeDrawTool = [This=this](const TSharedPtr<FUICommandInfo>& InCommand, ESlateFreeDrawToolType InType)
		{
			const FName ToolName = Private::GetToolNameSafe(InCommand);
			This->ToolCommands.Add(ToolName, InCommand);
			This->CommandList->MapAction(InCommand
				, FExecuteAction::CreateSP(This, &SEditorCanvas::ActivateFreeDrawTool, ToolName, InType)
				, FCanExecuteAction()
				, FIsActionChecked::CreateSP(This, &SEditorCanvas::IsToolActive, ToolName));
		};

	MapFreeDrawTool(InCommands.ToolFreeDraw, ESlateFreeDrawToolType::Freeform);
	MapFreeDrawTool(InCommands.ToolLasso   , ESlateFreeDrawToolType::Lasso);
}

void SEditorCanvas::BindBrushCommands(const FEditorCommands& InCommands)
{
	auto MapBrushSize = [This=this](const TSharedPtr<FUICommandInfo>& InCommand, float InBrushSize)
		{
			This->CommandList->MapAction(InCommand
				, FExecuteAction::CreateSP(This, &SEditorCanvas::SetBrushSize, InBrushSize)
				, FCanExecuteAction()
				, FIsActionChecked::CreateSPLambda(This,
					[This, InBrushSize]()->bool
					{
						return FMath::IsNearlyEqual(This->BrushStyle.Size, InBrushSize);
					}));
		};

	MapBrushSize(InCommands.BrushSmall , Private::BrushSizeSmall);
	MapBrushSize(InCommands.BrushMedium, Private::BrushSizeMedium);
	MapBrushSize(InCommands.BrushLarge , Private::BrushSizeLarge);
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

void SEditorCanvas::ActivateSelectTool()
{
	ActivateTool(Private::GetToolNameSafe(FEditorCommands::Get().ToolSelect),
		[]()->FSlateTool
		{
			return FSlateSelectionTool();
		});
}

void SEditorCanvas::ActivateAreaDrawTool(FName InToolName, ESlateAreaDrawToolType InDrawToolType)
{
	ActivateTool(InToolName,
		[InDrawToolType, this]()->FSlateTool
		{
			FSlateAreaDrawToolOptions Options;
			Options.StrokeOpacity = StrokeOpacity;
			Options.FillOpacity = FillOpacity;
			Options.bBidirectional = bBidirectionalArrow;
			return FSlateAreaDrawTool(InDrawToolType, Options);
		});
}

void SEditorCanvas::ActivateFreeDrawTool(FName InToolName, ESlateFreeDrawToolType InDrawToolType)
{
	ActivateTool(InToolName,
		[InDrawToolType, this]()->FSlateTool
		{
			FSlateFreeDrawToolOptions Options;
			Options.StrokeOpacity = StrokeOpacity;
			Options.FillOpacity = FillOpacity;
			return FSlateFreeDrawTool(InDrawToolType, Options);
		});
}

void SEditorCanvas::ActivateTool(FName InToolName, TFunctionRef<FSlateTool()> InCreateToolFunc)
{
	if (ActiveToolName != InToolName && DrawCanvas.IsValid())
	{
		ActiveToolName = InToolName;
		DrawCanvas->SetCurrentTool(InCreateToolFunc());
		UpdateToolboxLatestTools();
	}
}

void SEditorCanvas::ReactivateActiveTool()
{
	const TSharedPtr<FUICommandInfo>* const ToolCommand = ToolCommands.Find(ActiveToolName);
	if (ToolCommand && ToolCommand->IsValid())
	{
		ActiveToolName = NAME_None;
		CommandList->ExecuteAction(ToolCommand->ToSharedRef());
	}
}

bool SEditorCanvas::IsSelectionToolActive() const
{
	return IsToolActive(Private::GetToolNameSafe(FEditorCommands::Get().ToolSelect));
}

bool SEditorCanvas::IsToolActive(FName InToolName) const
{
	return ActiveToolName == InToolName;
}

void SEditorCanvas::SetBrushSize(float InBrushSize)
{
	if (!FMath::IsNearlyEqual(BrushStyle.Size, InBrushSize))
	{
		BrushStyle.Size = InBrushSize;
		UpdateCanvasBrushStyle();
		UpdateToolboxLatestTools();
	}
}

void SEditorCanvas::OnColorChanged(const FDoodleEditorColor& InColor)
{
	const FLinearColor Color = InColor.GetColor();
	if (!Color.Equals(BrushStyle.Color))
	{
		BrushStyle.Color = Color;
		UpdateCanvasBrushStyle();
	}
}

float SEditorCanvas::GetStrokeOpacity() const
{
	return StrokeOpacity;
}

void SEditorCanvas::SetStrokeOpacity(float InStrokeOpacity)
{
	StrokeOpacity = FMath::Clamp(InStrokeOpacity, 0.f, 1.f);
}

void SEditorCanvas::OnStrokeOpacityCommitted(float InStrokeOpacity, ETextCommit::Type InCommitType)
{
	SetStrokeOpacity(InStrokeOpacity);
	ReactivateActiveTool();
}

float SEditorCanvas::GetFillOpacity() const
{
	return FillOpacity;
}

void SEditorCanvas::SetFillOpacity(float InFillOpacity)
{
	FillOpacity = FMath::Clamp(InFillOpacity, 0.f, 1.f);
}

void SEditorCanvas::OnFillOpacityCommitted(float InFillOpacity, ETextCommit::Type InCommitType)
{
	SetFillOpacity(InFillOpacity);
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
		DrawCanvas->SetToolBrushStyle(BrushStyle);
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
