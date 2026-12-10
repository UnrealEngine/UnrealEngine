// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "IDetailCustomization.h"
#include "Materials/MaterialExpressionUMSL.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STableRow.h"

class FDetailColumnSizeData;
class FDragDropEvent;
class UEnum;
struct FAssetData;
class SVerticalBox;

/** An entry of the UMSL parameter list: a group header, or a parameter at the top level or inside a group. */
struct FMaterialExpressionUMSLParameterListItem
{
	/** For group headers, the name of the group. For parameters, the group they belong to, or None. */
	FName Group;

	/** Name of the parameter, or None for group headers. */
	FName Parameter;

	/** Parameters of a group header. */
	TArray<TSharedPtr<FMaterialExpressionUMSLParameterListItem>> Children;

	bool IsGroup() const
	{
		return Parameter.IsNone();
	}
};

/**
 * Edits the parameters of a UMSL expression as a list of cards that can be reordered and grouped by dragging
 * them by their handle, like layers in an image editor. Each card only shows the fields that apply to the parameter
 * type. Every edit is made through UE::MaterialUMSLEditing, as a script would make it, and a rejected one says why.
 */
class SMaterialExpressionUMSLParameters : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMaterialExpressionUMSLParameters)
	{}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMaterialExpressionUMSL* InExpression);

private:
	using FItemPtr = TSharedPtr<FMaterialExpressionUMSLParameterListItem>;

	/** What dropping a dragged entry does: moves the dragged parameter or group so it starts at Index. */
	struct FDropAction
	{
		FText Description;

		/** Group the dragged parameter joins, or None. Unused when a group is dragged. */
		FName Group;

		/** When the drop makes the group: the parameter dropped onto, which joins it with the dragged one. */
		FName GroupedParameter;

		/** Index of the dragged parameter, or of the first parameter of the dragged group, once dropped. */
		int32 Index = INDEX_NONE;
	};

	/** Schedules a rebuild of the list on the next frame, so the widget that triggered it isn't destroyed mid-event. */
	void RequestRebuild();
	EActiveTimerReturnType HandleRebuildTimer(double InCurrentTime, float InDeltaTime);

	/** Rebuilds the list when the parameters of the expression change, e.g. on undo or when a script edits them. */
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent);

	void Rebuild();

	TSharedRef<SWidget> MakeRow(const FItemPtr& Item);
	void ToggleGroupExpansion(FName Group);

	TSharedRef<SWidget> MakeGroupHeader(const FItemPtr& Item);
	TSharedRef<SWidget> MakeParameterCard(const FItemPtr& Item);

	/** Makes the bar at the bottom of the card of the parameter named Name that shows or hides its other fields. */
	TSharedRef<SWidget> MakeExpandButton(FName Name);
	TSharedRef<SWidget> MakeDragHandle(const FItemPtr& Item, bool bTall);

	/** Makes a row of a card, laid out like a Details panel row: Label in the name column, ValueWidget and TrailingWidget in the value column. */
	TSharedRef<SWidget> MakeFieldRow(const FText& Label, const FText& ToolTip, const TSharedRef<SWidget>& ValueWidget, const TSharedPtr<SWidget>& TrailingWidget = nullptr);

	/** The value widgets of the fields of the parameter named Name. */
	TSharedRef<SWidget> MakeNameWidget(FName Name);
	TSharedRef<SWidget> MakeTypeWidget(FName Name);
	TSharedRef<SWidget> MakeBoolWidget(FName Name, bool FMaterialExpressionUMSLParameter::* Member);
	TSharedRef<SWidget> MakeDefaultValueWidget(FName Name);

	/** Edits ScalarValue, or component Component of VectorValue when it isn't INDEX_NONE. */
	TSharedRef<SWidget> MakeNumberWidget(FName Name, int32 Component);

	/** Edits component Component of DoubleVectorValue. */
	TSharedRef<SWidget> MakeDoubleWidget(FName Name, int32 Component);

	/** Edits a float field of the parameter, e.g. the slider range. */
	TSharedRef<SWidget> MakeFloatFieldWidget(FName Name, float FMaterialExpressionUMSLParameter::* Member);

	/** Edits an integer of the parameter, which Get reads and Set writes, in [Min, Max]. */
	TSharedRef<SWidget> MakeIntWidget(FName Name, TFunction<int32(const FMaterialExpressionUMSLParameter&)> Get, TFunction<void(FMaterialExpressionUMSLParameter&, int32)> Set, int32 Min, int32 Max);

	/** Edits a text of the parameter, which Get reads and Set writes, on a single line or on several. */
	TSharedRef<SWidget> MakeTextWidget(FName Name, TFunction<FText(const FMaterialExpressionUMSLParameter&)> Get, TFunction<void(FMaterialExpressionUMSLParameter&, const FText&)> Set, const FText& HintText, bool bMultiLine = false);

	/** Picks a value of Enum, which Get reads and Set writes. IsAllowed, when set, filters the values listed. */
	TSharedRef<SWidget> MakeEnumWidget(FName Name, const UEnum* Enum, TFunction<int64(const FMaterialExpressionUMSLParameter&)> Get, TFunction<void(FMaterialExpressionUMSLParameter&, int64)> Set, TFunction<bool(int64)> IsAllowed = nullptr);

	/** Picks an asset of Class, which Get reads and Set writes. ShouldFilter, when set, hides the assets it returns true for. */
	TSharedRef<SWidget> MakeObjectWidget(FName Name, UClass* Class, TFunction<UObject*(const FMaterialExpressionUMSLParameter&)> Get, TFunction<void(FMaterialExpressionUMSLParameter&, UObject*)> Set, TFunction<bool(const FAssetData&)> ShouldFilter = nullptr);

	/** Picks the default value of a float among the entries of its enumeration. */
	TSharedRef<SWidget> MakeEnumerationValueWidget(FName Name, UObject* Enumeration);

	/** Shows VectorValue as a color, which a color picker edits. */
	TSharedRef<SWidget> MakeColorWidget(FName Name);
	void OpenColorPicker(FName Name);

	/** Returns the parameter named Name, or null if there is none, e.g. while the list is rebuilt after a removal. */
	const FMaterialExpressionUMSLParameter* FindParameter(FName Name) const;

	/** Replaces the parameter named Name with a copy changed by Edit, or shows why it can't be. Returns false if it can't be. */
	bool EditParameter(FName Name, TFunctionRef<void(FMaterialExpressionUMSLParameter&)> Edit);

	/** Shows Error, the outcome of an edit of UE::MaterialUMSLEditing, until the next edit. Returns whether the edit succeeded. */
	bool ShowEditError(const FString& Error);

	TOptional<EItemDropZone> OnCanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, FItemPtr TargetItem);
	FReply OnAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, FItemPtr TargetItem);

	/**
	 * Computes what dropping Dragged in DropZone of Target does. Dropping a parameter onto one that isn't in a group
	 * makes a group of both. Returns false, with the reason in OutAction.Description if any, when the drop isn't
	 * allowed: groups don't nest.
	 */
	bool ComputeDrop(const FItemPtr& Dragged, EItemDropZone DropZone, const FItemPtr& Target, FDropAction& OutAction) const;

	void RenameGroup(FName OldName, const FText& NewName);
	FReply OnAddParameter();
	FReply OnRemoveParameter(FName Name);

	TWeakObjectPtr<UMaterialExpressionUMSL> Expression;

	/** Width of the name and value columns, shared by every row like in the Details panel. */
	TSharedPtr<FDetailColumnSizeData> ColumnSizeData;

	/**
	 * Holds a row per visible entry. Not a list view: the panel sits in a Details panel row, whose height comes from its
	 * content, while a list view only generates the rows that fit the height it was given.
	 */
	TSharedPtr<SVerticalBox> RowsBox;

	/** Top-level entries: group headers (with their parameters as children) and ungrouped parameters. */
	TArray<FItemPtr> RootItems;

	/** The parameters the list was built from. */
	TArray<FMaterialExpressionUMSLParameter> BuiltParameters;

	/** Groups the user collapsed, kept across rebuilds. */
	TSet<FName> CollapsedGroups;

	/** Parameters whose cards show all their fields, kept across rebuilds. */
	TSet<FName> ExpandedParameters;

	bool bRebuildRequested = false;

	/** Only parameters whose name or group contains this text are shown. */
	FString FilterText;

	/** Why the last edit was rejected, shown until the next edit. */
	FText EditError;
};

/**
 * Edits the material cache tags of a UMSL expression as a list of cards, like the parameters: a name the code
 * samples the caches by and a tag asset each. Every edit is made through UE::MaterialUMSLEditing.
 */
class SMaterialExpressionUMSLMaterialCacheTags : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMaterialExpressionUMSLMaterialCacheTags)
	{}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMaterialExpressionUMSL* InExpression);

private:
	/** Schedules a rebuild of the cards on the next frame, so the widget that triggered it isn't destroyed mid-event. */
	void RequestRebuild();
	EActiveTimerReturnType HandleRebuildTimer(double InCurrentTime, float InDeltaTime);
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent);
	void Rebuild();

	/** The card of the tag at Index, which reads the tag there whenever it shows or edits it. */
	TSharedRef<SWidget> MakeTagCard(int32 Index);

	/** Adds a tag with a free name and no asset, the default attributes. */
	FReply OnAddTag();

	/** Shows Error, the outcome of an edit of UE::MaterialUMSLEditing, until the next edit. */
	void ShowEditError(const FString& Error);

	TWeakObjectPtr<UMaterialExpressionUMSL> Expression;
	TSharedPtr<SVerticalBox> Cards;

	/** Number of cards, one per tag. Only adding or removing tags rebuilds them. */
	int32 NumCards = 0;

	bool bRebuildRequested = false;

	/** Why the last edit was refused, shown above the cards. */
	FText EditError;
};

class FMaterialExpressionUMSLDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
};
