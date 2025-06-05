// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "SGraphNode.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "RigVMModel/RigVMPin.h"
#include "RigVMBlueprint.h"
#include "Overrides/SOverrideStatusWidget.h"

#define UE_API RIGVMEDITOR_API

class URigVMEdGraphNode;
class STableViewBase;
class SOverlay;
class SGraphPin;
class UEdGraphPin;

class SRigVMGraphNode : public SGraphNode
{
public:
	SLATE_BEGIN_ARGS(SRigVMGraphNode)
		: _GraphNodeObj(nullptr)
		{}

	SLATE_ARGUMENT(URigVMEdGraphNode*, GraphNodeObj)

	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);

	// SGraphNode interface
	UE_API virtual TSharedRef<SWidget> CreateTitleWidget(TSharedPtr<SNodeTitle> InNodeTitle) override;

	UE_API virtual void EndUserInteraction() const override;
	UE_API virtual void MoveTo(const FVector2f& NewPosition, FNodeSet& NodeFilter, bool bMarkDirty = true) override;
	UE_API virtual void AddPin( const TSharedRef<SGraphPin>& PinToAdd ) override;
	UE_API virtual void CreateStandardPinWidget(UEdGraphPin* CurPin) override;
	virtual void SetDefaultTitleAreaWidget(TSharedRef<SOverlay> DefaultTitleAreaWidget) override
	{
		TitleAreaWidget = DefaultTitleAreaWidget;
	}
	UE_API virtual const FSlateBrush * GetNodeBodyBrush() const override;
	UE_API virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	UE_API virtual FReply OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;

	UE_API virtual TSharedRef<SWidget> CreateNodeContentArea() override;
	UE_API virtual void GetOverlayBrushes(bool bSelected, const FVector2f& WidgetSize, TArray<FOverlayBrushInfo>& Brushes) const override;
	UE_API virtual void GetNodeInfoPopups(FNodeInfoContext* Context, TArray<FGraphInformationPopupInfo>& Popups) const override;
	UE_API virtual TArray<FOverlayWidgetInfo> GetOverlayWidgets(bool bSelected, const FVector2f& WidgetSize) const override;
	UE_API virtual void OnFocusLost(const FFocusEvent& InFocusEvent) override;

	UE_API virtual void RefreshErrorInfo() override;
	UE_API virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual bool IsHidingPinWidgets() const override { return UseLowDetailNodeContent(); }
	UE_API virtual bool UseLowDetailPinNames() const override;
	UE_API virtual void UpdateGraphNode() override;
	UE_API void UpdateStandardNode();
	UE_API void UpdateCompactNode();

	UE_API void CreateAddPinButton();

	UE_API void CreateWorkflowWidgets();

	/** Callback function executed when Add pin button is clicked */
	UE_API virtual FReply OnAddPin() override;

protected:

	UE_API bool UseLowDetailNodeContent() const;

	UE_API FVector2D GetLowDetailDesiredSize() const;

	UE_API EVisibility GetTitleVisibility() const;
	UE_API EVisibility GetArrayPlusButtonVisibility(URigVMPin* InModelPin) const;

	UE_API FText GetPinLabel(TWeakPtr<SGraphPin> GraphPin) const;

	UE_API virtual TOptional<FSlateColor> GetHighlightColor(const SGraphPin* InGraphPin) const override;
	UE_API FSlateColor GetVariableLabelTextColor(TWeakObjectPtr<URigVMFunctionReferenceNode> FunctionReferenceNode, FName InVariableName) const;
	UE_API FText GetVariableLabelTooltipText(TWeakObjectPtr<URigVMBlueprint> InBlueprint, FName InVariableName) const;

	UE_API FReply HandleAddArrayElement(FString InModelPinPath);

	UE_API void HandleNodeTitleDirtied();
	UE_API void HandleNodePinsChanged();
	UE_API void HandleNodeBeginRemoval();

	UE_API FText GetInstructionCountText() const;
	UE_API FText GetInstructionDurationText() const;

	UE_API TSharedRef<SWidget> OnOverrideWidgetMenu() const;

protected:

	UE_API int32 GetNodeTopologyVersion() const;
	UE_API EVisibility GetPinVisibility(int32 InPinInfoIndex, bool bAskingForSubPin) const;
	UE_API const FSlateBrush * GetExpanderImage(int32 InPinInfoIndex, bool bLeft, bool bHovered) const;
	UE_API FReply OnExpanderArrowClicked(int32 InPinInfoIndex);
	UE_API void HandleModifiedEvent(ERigVMGraphNotifType InNotifType, URigVMGraph* InGraph, UObject* InSubject);
	UE_API virtual void UpdatePinTreeView();
	UE_API ERigVMNodeDefaultValueOverrideState::Type GetPinDefaultValueOverrideState() const;
	UE_API bool IsCategoryPin(const SGraphPin* InGraphPin) const;
	UE_API EOverrideWidgetStatus::Type GetOverrideStatus() const;

	/** Cached widget title area */
	TSharedPtr<SOverlay> TitleAreaWidget;

	int32 NodeErrorType;

	TSharedPtr<SImage> VisualDebugIndicatorWidget;
	TSharedPtr<STextBlock> InstructionCountTextBlockWidget;
	TSharedPtr<STextBlock> InstructionDurationTextBlockWidget;
	TSharedPtr<SOverrideStatusWidget> OverrideStatusWidget; 

	static UE_API const FSlateBrush* CachedImg_CR_Pin_Connected;
	static UE_API const FSlateBrush* CachedImg_CR_Pin_Disconnected;

	/** Cache the node title so we can invalidate it */
	TSharedPtr<SNodeTitle> NodeTitle;

	TWeakObjectPtr<URigVMBlueprint> Blueprint;

	FVector2D LastHighDetailSize;

	struct FPinInfo
	{
		int32 Index;
		int32 ParentIndex;
		bool bIsCategoryPin;
		bool bHasChildren;
		bool bHideInputWidget;
		bool bIsContainer;
		int32 Depth;
		FString Identifier;
		TSharedPtr<SGraphPin> InputPinWidget;
		TSharedPtr<SGraphPin> OutputPinWidget;
		bool bExpanded;
		bool bAutoHeight;
		bool bShowOnlySubPins;
	};

	
	/**
	 * Simple tagging metadata
	 */
	class FPinInfoMetaData : public ISlateMetaData
	{
	public:
		SLATE_METADATA_TYPE(FPinInfoMetaData, ISlateMetaData)

		FPinInfoMetaData(const FString& InCPPType, const FString& InBoundVariableName)
		: CPPType(InCPPType)
		, BoundVariableName(InBoundVariableName)
		{}

		FString CPPType;
		FString BoundVariableName;
	};
	
	TArray<FPinInfo> PinInfos;
	TWeakObjectPtr<URigVMNode> ModelNode;

	// Pins to keep after calling HandleNodePinsChanged. We recycle these pins in
	// CreateStandardPinWidget.
	TMap<const UEdGraphPin *, TSharedRef<SGraphPin>> PinsToKeep;

	// Delayed pin deletion. To deal with the fact that pin deletion cannot occur until we
	// have re-generated the pin list. SRigVMGraphNode has already relinquished them
	// but we still have a pointer to them in our pin widget.
	TSet<UEdGraphPin *> PinsToDelete;
};

#undef UE_API
