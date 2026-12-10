// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialGraph/MaterialGraphNode_FunctionCall.h"
#include "EdGraphUtilities.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "MaterialGraph/MaterialGraphNode_Comment.h"
#include "MaterialEditorUtilities.h"
#include "MaterialGraph/MaterialGraph.h"
#include "MaterialGraph/MaterialGraphSchema.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionBuildData.h"
#include "MaterialEditor/MaterialNodes/SGraphNodeMaterialBase.h"
#include "SGraphPanel.h"
#include "SGraphPreviewer.h"
#include "Types/WidgetActiveTimerDelegate.h"
#include "Widgets/SWindow.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialGraphNode_FunctionCall)

/** Graph previewer for the function preview popup.*/
class SMaterialFunctionGraphPreviewer : public SGraphPreviewer
{
public:
	SLATE_BEGIN_ARGS(SMaterialFunctionGraphPreviewer) {}
		SLATE_ATTRIBUTE(FText, CornerOverlayText)
		SLATE_ARGUMENT(TSharedPtr<SWidget>, TitleBar)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UEdGraph* InGraphObj)
	{
		SGraphPreviewer::FArguments BaseArgs;
		BaseArgs.CornerOverlayText(InArgs._CornerOverlayText);
		BaseArgs.ShowGraphStateOverlay(false);
		BaseArgs.TitleBar(InArgs._TitleBar);
		SGraphPreviewer::Construct(BaseArgs, InGraphObj);

		// Fade the owning popup window
		// Can't use the native intro morph because the auto-wrapped description
		// modifies the pop-up and jumps the morph to its end.
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SMaterialFunctionGraphPreviewer::FadeInWindowTimer));

		// Handle window dismissal when the user clicks outside it.
		ClickOutsideHandle = FSlateApplication::Get().OnApplicationMousePreInputButtonDownListener().AddSP(this, &SMaterialFunctionGraphPreviewer::OnGlobalMouseDown);
	}

	virtual ~SMaterialFunctionGraphPreviewer() override
	{
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().OnApplicationMousePreInputButtonDownListener().Remove(ClickOutsideHandle);
		}
	}

	virtual bool SupportsKeyboardFocus() const override
	{
		return true;
	}

	// Ctrl+C copies the selected nodes so they can be pasted into a graph; Esc dismisses the popup.
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		if (InKeyEvent.GetKey() == EKeys::C && InKeyEvent.IsControlDown())
		{
			CopySelectedNodes();
			return FReply::Handled();
		}
		if (InKeyEvent.GetKey() == EKeys::Escape)
		{
			CloseOwningWindow();
			return FReply::Handled();
		}
		return SGraphPreviewer::OnKeyDown(MyGeometry, InKeyEvent);
	}

private:
	void OnGlobalMouseDown(const FPointerEvent& PointerEvent)
	{
		TSharedPtr<SWindow> OwningWindow = FSlateApplication::Get().FindWidgetWindow(AsShared());
		if (OwningWindow.IsValid() && !OwningWindow->IsScreenspaceMouseWithin(PointerEvent.GetScreenSpacePosition()))
		{
			OwningWindow->RequestDestroyWindow();
		}
	}

	void CloseOwningWindow()
	{
		if (TSharedPtr<SWindow> OwningWindow = FSlateApplication::Get().FindWidgetWindow(AsShared()))
		{
			OwningWindow->RequestDestroyWindow();
		}
	}

	FDelegateHandle ClickOutsideHandle;

	// How long the popup window's fade-in takes, in seconds.
	static constexpr float FadeInDuration = 0.2f;

	EActiveTimerReturnType FadeInWindowTimer(double InCurrentTime, float InDeltaTime)
	{
		TSharedPtr<SWindow> OwningWindow = FSlateApplication::Get().FindWidgetWindow(AsShared());
		if (!OwningWindow.IsValid())
		{
			// Not presented in a window yet - keep the fade pending
			return EActiveTimerReturnType::Continue;
		}

		// This gets reached first frame the window actually exists.
		// Register that time as begin, so window creation cost
		// (which can exceed the fade duration) doesn't eat the animation.
		if (FadeInStartTime < 0.0)
		{
			FadeInStartTime = InCurrentTime;
		}

		const float Alpha = FMath::Clamp(static_cast<float>(InCurrentTime - FadeInStartTime) / FadeInDuration, 0.0f, 1.0f);
		OwningWindow->SetOpacity(Alpha);
		return Alpha >= 1.0f ? EActiveTimerReturnType::Stop : EActiveTimerReturnType::Continue;
	}

	// Set on the timer's first tick with a window; -1 until then.
	double FadeInStartTime = -1.0;

	void CopySelectedNodes() const
	{
		FGraphPanelSelectionSet SelectedNodes;
		for (const TObjectPtr<UObject>& SelectedNode : GraphPanel->SelectionManager.SelectedNodes)
		{
			SelectedNodes.Add(SelectedNode);
		}
		if (SelectedNodes.Num() == 0)
		{
			return;
		}

		for (UObject* SelectedNode : SelectedNodes)
		{
			if (UEdGraphNode* Node = Cast<UEdGraphNode>(SelectedNode))
			{
				Node->PrepareForCopying();
			}
		}

		FString ExportedText;
		FEdGraphUtilities::ExportNodesToText(SelectedNodes, ExportedText);
		FPlatformApplicationMisc::ClipboardCopy(*ExportedText);

		// Restore the expressions' outers changed by PrepareForCopying
		for (UObject* SelectedNode : SelectedNodes)
		{
			if (UMaterialGraphNode* Node = Cast<UMaterialGraphNode>(SelectedNode))
			{
				Node->PostCopyNode();
			}
			else if (UMaterialGraphNode_Comment* Comment = Cast<UMaterialGraphNode_Comment>(SelectedNode))
			{
				Comment->PostCopyNode();
			}
		}
	}
};

class SGraphNodeMaterialFunctionCall : public SGraphNodeMaterialBase
{
public:
	SLATE_BEGIN_ARGS(SGraphNodeMaterialFunctionCall) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMaterialGraphNode* InNode)
	{
		SGraphNodeMaterialBase::FArguments BaseArgs;
		SGraphNodeMaterialBase::Construct(BaseArgs, InNode);
	}

	virtual TSharedPtr<IToolTip> GetToolTip() override;

	// Summons the preview popup when the modifier chord is held while hovering the node
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	virtual void CreateAdvancedViewArrow(TSharedPtr<SVerticalBox> MainBox) override
	{
		if (GraphNode && MainBox.IsValid()
			&& ENodeAdvancedPins::NoPins != GraphNode->AdvancedPinDisplay)
		{
			MainBox->AddSlot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Top)
			.Padding(3, 0, 3, 3)
			[
				SNew(SCheckBox)
				.Visibility(this, &SGraphNodeMaterialFunctionCall::AdvancedViewArrowVisibility)
				.OnCheckStateChanged(this, &SGraphNodeMaterialFunctionCall::OnAdvancedViewChanged)
				.IsChecked(this, &SGraphNodeMaterialFunctionCall::IsAdvancedViewChecked)
				.Cursor(EMouseCursor::Default)
				.ToolTipText(NSLOCTEXT("MaterialGraphNode", "FunctionCallAdvancedView", "Toggle visibility of unconnected pins"))
				.Style(FAppStyle::Get(), "Graph.Node.AdvancedView")
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Center)
					[
						SNew(SImage)
						.Image(this, &SGraphNodeMaterialFunctionCall::GetAdvancedViewArrow)
					]
				]
			];
		}
	}

private:
	static bool ShouldShowFunctionPreviewTooltip()
	{
		// Summoning the preview requires Ctrl+Alt. Plain Ctrl would spawn previews during Ctrl+Click multi-select
		// sweeps. Once open the popup is open, the keys can be released, and it stays until a click
		// outside it (or Esc).
		const FModifierKeysState ModifierKeys = FSlateApplication::Get().GetModifierKeys();
		return ModifierKeys.IsControlDown() && ModifierKeys.IsAltDown();
	}

	// Preview size in Slate units. DPI-corrected and clamped.
	static FVector2D GetPreviewTooltipSize()
	{
		const FVector2f CursorPos = FSlateApplication::Get().GetCursorPos();
		const FSlateRect WorkArea = FSlateApplication::Get().GetWorkArea(FSlateRect(CursorPos.X, CursorPos.Y, CursorPos.X, CursorPos.Y));
		float DPIScale = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(CursorPos.X, CursorPos.Y);
		if (DPIScale <= 0.0f)
		{
			DPIScale = 1.0f;
		}
		const FVector2f WorkAreaSize = WorkArea.GetSize() / DPIScale;
		return FVector2D(
			FMath::Clamp(WorkAreaSize.X * 0.35f, 640.0f, 1600.0f),
			FMath::Clamp(WorkAreaSize.Y * 0.35f, 360.0f, 900.0f));
	}

	void BuildPreviewGraph();
	void OpenPreviewPopup(const FVector2f& SummonLocation);
	TSharedRef<SWidget> BuildPreviewPopupContent(UMaterialGraph* GraphToPreview, TSharedPtr<SWidget>& OutFocusTarget);
	FText GetFunctionNameText() const;
	FText GetTooltipTextForNode() const
	{
		// GraphNode->GetTooltipText() embeds the function's Description into ~40 character lines with
		// newlines, which forces wraps. Return the raw Description and let the text block wrap at the available width.
		const UMaterialExpressionMaterialFunctionCall* FunctionCall = MaterialNode ? Cast<UMaterialExpressionMaterialFunctionCall>(MaterialNode->MaterialExpression) : nullptr;
		const UMaterialFunctionInterface* FunctionInterface = FunctionCall ? FunctionCall->MaterialFunction.Get() : nullptr;
		if (FunctionInterface)
		{
			return FunctionInterface->GetDescriptionText();
		}
		return GraphNode->GetTooltipText();
	}

	// Use the Function's StateId to check whether it might have been changed and the graph needs to be recreated.
	FGuid CachedFunctionStateId;

	// The preview popup window currently open for this node, if any.
	TWeakPtr<SWindow> ActivePreviewWindow;

	TStrongObjectPtr<UMaterialGraph> PreviewGraph;
};

TSharedPtr<IToolTip> SGraphNodeMaterialFunctionCall::GetToolTip()
{
	// Suppress the description tooltip while the preview popup is being summoned or is open.
	if (ActivePreviewWindow.IsValid() || ShouldShowFunctionPreviewTooltip())
	{
		return nullptr;
	}
	return SGraphNodeMaterialBase::GetToolTip();
}

FReply SGraphNodeMaterialFunctionCall::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (ShouldShowFunctionPreviewTooltip() && !ActivePreviewWindow.IsValid())
	{
		OpenPreviewPopup(MouseEvent.GetScreenSpacePosition());
	}
	return SGraphNodeMaterialBase::OnMouseMove(MyGeometry, MouseEvent);
}

void SGraphNodeMaterialFunctionCall::OpenPreviewPopup(const FVector2f& SummonLocation)
{
	BuildPreviewGraph();
	UMaterialGraph* GraphToPreview = PreviewGraph.Get();
	if (!GraphToPreview)
	{
		return;
	}

	FSlateApplication& SlateApp = FSlateApplication::Get();

	TSharedPtr<SWindow> ParentWindow = SlateApp.FindWidgetWindow(AsShared());
	if (!ParentWindow.IsValid())
	{
		return;
	}

	TSharedPtr<SWidget> FocusTarget;
	TSharedRef<SWidget> Content = BuildPreviewPopupContent(GraphToPreview, FocusTarget);

	// Measure the content so the summon position can be clamped onto the monitor's work area
	const float Scale = SlateApp.GetApplicationScale() * ParentWindow->GetNativeWindow()->GetDPIScaleFactor();
	Content->SlatePrepass(Scale);
	const FVector2f WindowSize = FVector2f(Content->GetDesiredSize()) * Scale;
	const FVector2f AdjustedSummonLocation = SlateApp.CalculatePopupWindowPosition(
		FSlateRect(SummonLocation.X, SummonLocation.Y, SummonLocation.X, SummonLocation.Y),
		WindowSize,
		/*bAutoAdjustForDPIScale =*/ false);
	
	// Create the window directly to support transparency for the fade-in effect, similar to a tooltip.
	// Dismissal is handled by SMaterialFunctionGraphPreviewer (click outside or Esc), 
	// and parenting as a native child window ties the popup's lifetime to the material editor's window.
	TSharedRef<SWindow> PreviewWindow = SNew(SWindow)
		.Type(EWindowType::Menu)
		.IsPopupWindow(true)
		.SizingRule(ESizingRule::Autosized)
		.ScreenPosition(AdjustedSummonLocation)
		.AutoCenter(EAutoCenter::None)
		.SupportsTransparency(EWindowTransparency::PerWindow)
		.InitialOpacity(0.0f)
		.FocusWhenFirstShown(true)
		.ActivationPolicy(EWindowActivationPolicy::Always)
		[
			Content
		];

	ActivePreviewWindow = PreviewWindow;
	SlateApp.AddWindowAsNativeChild(PreviewWindow, ParentWindow.ToSharedRef(), /*bShowImmediately =*/ true);

	// Focus the preview window
	if (FocusTarget.IsValid())
	{
		SlateApp.SetKeyboardFocus(FocusTarget);
	}
}

void SGraphNodeMaterialFunctionCall::BuildPreviewGraph()
{
	UMaterialExpressionMaterialFunctionCall* FunctionCall = MaterialNode ? Cast<UMaterialExpressionMaterialFunctionCall>(MaterialNode->MaterialExpression) : nullptr;
	UMaterialFunctionInterface* FunctionInterface = FunctionCall ? FunctionCall->MaterialFunction.Get() : nullptr;
	UMaterialFunction* BaseFunction = FunctionInterface ? FunctionInterface->GetBaseFunction() : nullptr;

	if (!BaseFunction || BaseFunction->GetPackage()->HasAnyPackageFlags(PKG_Cooked | PKG_FilterEditorOnly))
	{
		PreviewGraph.Reset();
		return;
	}
	
	if (PreviewGraph.IsValid() && CachedFunctionStateId == BaseFunction->StateId)
	{
		// Graph with same content already exists
		return;
	}

	// Transient container material for the function's expressions; it is never compiled or rendered,
	// it only exists because UMaterialGraph::RebuildGraph requires a Material to enumerate expressions from.
	UMaterial* PreviewMaterial = NewObject<UMaterial>(GetTransientPackage());
	PreviewMaterial->bIsPreviewMaterial = true;

	// RebuildGraph writes GraphNode/SubgraphExpression on the expressions it visits, so build from a
	// duplicate to avoid clobbering a function that is open in another material editor.
	UMaterialFunction* FunctionCopy = CastChecked<UMaterialFunction>(StaticDuplicateObject(BaseFunction, GetTransientPackage(), NAME_None, ~RF_Standalone, UMaterialFunction::StaticClass()));

	PreviewMaterial->GetPartial<FMaterialBuildData>().AssignExpressionCollection(FunctionCopy->GetPartial<FMaterialFunctionBuildData>().GetExpressionCollection());
	FMaterialEditorUtilities::SetupMFExpressionsForPreview(PreviewMaterial->GetPartial<FMaterialBuildData>().GetExpressions(), PreviewMaterial);

	// Expression preview thumbnails are live renders served by an open FMaterialEditor, which this
	// headless graph doesn't have, so they would all paint as empty squares. Collapse the duplicated
	// expressions so their nodes render in compact form without the dead preview area.
	for (UMaterialExpression* Expression : PreviewMaterial->GetPartial<FMaterialBuildData>().GetExpressions())
	{
		Expression->bCollapsed = true;
	}

	UMaterialGraph* Graph = CastChecked<UMaterialGraph>(FBlueprintEditorUtils::CreateNewGraph(
		GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UMaterialGraph::StaticClass()),
		UMaterialGraph::StaticClass(),
		UMaterialGraphSchema::StaticClass()));
	Graph->Material = PreviewMaterial;
	Graph->MaterialFunction = FunctionCopy;
	Graph->RebuildGraph();

	PreviewGraph.Reset(Graph);
	CachedFunctionStateId = BaseFunction->StateId;
}

TSharedRef<SWidget> SGraphNodeMaterialFunctionCall::BuildPreviewPopupContent(UMaterialGraph* GraphToPreview, TSharedPtr<SWidget>& OutFocusTarget)
{
	// Snapshot the texts: the popup can outlive this node widget (e.g. a graph refresh while it is
	// open), so its content must not hold attribute bindings into the widget.
	const FText DescriptionText = GetTooltipTextForNode();
	const FText FunctionNameText = GetFunctionNameText();
	const FVector2D PreviewSize = GetPreviewTooltipSize();

	TSharedPtr<SMaterialFunctionGraphPreviewer> Previewer;

	TSharedRef<SWidget> Content =
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush(TEXT("Menu.Background")))
		[
			// Constrain the whole popup to the preview width: an auto-wrapping text block still reports
			// its unwrapped width as desired size, so left unconstrained a long description would widen
			// the popup beyond the preview box instead of wrapping at its edge.
			// The size is snapshotted at build time: the content is rebuilt on every summon, and anything
			// that changes the relevant monitor dismisses the popup first.
			SNew(SBox)
			.WidthOverride(static_cast<float>(PreviewSize.X))
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew( STextBlock )
					.Text(DescriptionText)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.AutoWrapText(true)
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(static_cast<float>(PreviewSize.Y))
					[
						SAssignNew(Previewer, SMaterialFunctionGraphPreviewer, GraphToPreview)
						.CornerOverlayText(NSLOCTEXT("MaterialGraphNode", "FunctionCallPreviewCornerText", "Material Function"))
						.TitleBar(
							SNew(SBorder)
							.BorderImage(FAppStyle::GetBrush(TEXT("Graph.TitleBackground")))
							.HAlign(HAlign_Fill)
							[
								SNew(SHorizontalBox)
								+SHorizontalBox::Slot()
								.HAlign(HAlign_Center)
								.FillWidth(1.f)
								[
									SNew(STextBlock)
									.Text(FunctionNameText)
									.TextStyle(FAppStyle::Get(), TEXT("GraphBreadcrumbButtonText"))
								]
							])
					]
				]
			]
		];

	OutFocusTarget = Previewer;
	return Content;
}

FText SGraphNodeMaterialFunctionCall::GetFunctionNameText() const
{
	// Read from the original function asset, not the transient duplicate (its name is autogenerated).
	const UMaterialExpressionMaterialFunctionCall* FunctionCall = MaterialNode ? Cast<UMaterialExpressionMaterialFunctionCall>(MaterialNode->MaterialExpression) : nullptr;
	const UMaterialFunctionInterface* FunctionInterface = FunctionCall ? FunctionCall->MaterialFunction.Get() : nullptr;
	if (FunctionInterface)
	{
		const FString Caption = FunctionInterface->GetUserExposedCaption();
		return FText::FromString(!Caption.IsEmpty() ? Caption : FunctionInterface->GetName());
	}
	return GraphNode->GetNodeTitle(ENodeTitleType::ListView);
}

UMaterialGraphNode_FunctionCall::UMaterialGraphNode_FunctionCall(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{}

void UMaterialGraphNode_FunctionCall::AllocateDefaultPins()
{
	Super::AllocateDefaultPins();

	const UMaterialExpressionMaterialFunctionCall* FunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(MaterialExpression);
	if (!FunctionCall)
	{
		return;
	}

	for (UEdGraphPin* Pin : Pins)
	{
		// Connected pins are always visible.
		// Mark all pins as Advanced, allowing only connected
		// pins to be visible when AdvancedPinDisplay is hidden.
		Pin->bAdvancedView = true;
	}

	AdvancedPinDisplay = FunctionCall->bShowUnusedPins ? ENodeAdvancedPins::Shown : ENodeAdvancedPins::Hidden;
}

void UMaterialGraphNode_FunctionCall::OnAdvancedViewToggled(bool bInAdvancedViewVisible)
{
	Super::OnAdvancedViewToggled(bInAdvancedViewVisible);

	if (UMaterialExpressionMaterialFunctionCall* FunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(MaterialExpression))
	{
		FunctionCall->Modify();
		FunctionCall->bShowUnusedPins = bInAdvancedViewVisible;
		MaterialDirtyDelegate.ExecuteIfBound();
	}
}

TSharedPtr<SGraphNode> UMaterialGraphNode_FunctionCall::CreateVisualWidget()
{
	return SNew(SGraphNodeMaterialFunctionCall, this);
}
