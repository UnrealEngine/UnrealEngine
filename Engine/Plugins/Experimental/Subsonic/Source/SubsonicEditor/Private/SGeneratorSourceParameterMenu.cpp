// Copyright Epic Games, Inc. All Rights Reserved.

#include "SGeneratorSourceParameterMenu.h"

#include "AudioParameter.h"
#include "EdGraph/EdGraphSchema.h"
#include "Framework/Application/SlateApplication.h"
#include "GraphActionNode.h"
#include "IMetaSoundGraphPanelPinFactory.h"
#include "Math/Color.h"
#include "MetasoundEditorModule.h"
#include "Modules/ModuleManager.h"
#include "SGraphActionMenu.h"
#include "SGraphPalette.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "UObject/NameTypes.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "GeneratorSourceParameterMenu"

namespace GeneratorSourceParameterMenuPrivate
{
	// Sentinel group names produced by the engine-side CollectAvailableParameters.
	static const FLazyName DefaultGroupName("Default");

	// MetaSound interfaces declare a hidden "ParamPack" input that ferries opaque
	// key/value blobs at runtime; surfacing it in the menu would only confuse the user.
	static const FLazyName ParamPackName("ParamPack");

	// Schema action backing one row in the menu. Selection routes through SGraphActionMenu's
	// OnActionSelected callback, which fires the customization's set-parameter handler -
	// PerformAction is a no-op (we have no graph or pin context to operate on).
	struct FSetSubsonicParameterAction : public FEdGraphSchemaAction
	{
		using FAvailableSourceParameter = UE::Subsonic::FAvailableSourceParameter;

		static FName StaticGetTypeId()
		{
			static const FName Type("FSetSubsonicParameterAction");
			return Type;
		}
		virtual FName GetTypeId() const override { return StaticGetTypeId(); }

		FAvailableSourceParameter Candidate;

		FSetSubsonicParameterAction() = default;

		FSetSubsonicParameterAction(FText InCategory, FText InMenuDesc, FText InToolTip, int32 InGrouping, FAvailableSourceParameter InCandidate)
			: FEdGraphSchemaAction(MoveTemp(InCategory), MoveTemp(InMenuDesc), MoveTemp(InToolTip), InGrouping)
			, Candidate(MoveTemp(InCandidate))
		{
		}

		virtual UEdGraphNode* PerformAction(UEdGraph* /*ParentGraph*/, UEdGraphPin* /*FromPin*/, const FVector2f& /*Location*/, bool /*bSelectNewNode*/) override
		{
			return nullptr;
		}
		virtual UEdGraphNode* PerformAction(UEdGraph* /*ParentGraph*/, TArray<UEdGraphPin*>& /*FromPins*/, const FVector2f& /*Location*/, bool /*bSelectNewNode*/) override
		{
			return nullptr;
		}
	};

	// Builds a 12x12 colored DataType icon using the same public APIs the MetaSound asset
	// editor's Members panel uses. Falls back to a fixed-size spacer when DataType is
	// NAME_None so row heights stay consistent.
	static TSharedRef<SWidget> BuildDataTypeIconWidget(FName DataTypeName)
	{
		using namespace Metasound::Editor;

		if (DataTypeName.IsNone())
		{
			return SNew(SSpacer).Size(FVector2D(16.0f, 12.0f));
		}

		IMetasoundEditorModule& EditorModule = FModuleManager::GetModuleChecked<IMetasoundEditorModule>(IMetasoundEditorModule::ModuleName);
		const FSlateBrush* Brush = EditorModule.GetIconBrush(DataTypeName, /*bIsConstructorType=*/false);

		const TSharedRef<Metasound::Editor::IMetaSoundGraphPanelPinFactory> PinFactory = EditorModule.GetGraphPanelPinFactory();
		const FEdGraphPinType* PinType = PinFactory->FindPinType(DataTypeName);
		const FLinearColor Color = PinType ? PinFactory->GetPinColor(*PinType) : PinFactory->GetPinColor(FEdGraphPinType());

		return SNew(SImage)
			.Image(Brush)
			.ColorAndOpacity(FSlateColor(Color))
			.DesiredSizeOverride(FVector2D(12.0f, 12.0f));
	}
} // namespace GeneratorSourceParameterMenuPrivate

void SGeneratorSourceParameterMenu::Construct(const FArguments& InArgs)
{
	GroupedCandidates = InArgs._GroupedCandidates;
	OnParameterSelectedDelegate = InArgs._OnParameterSelected;

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		.Padding(5)
		[
			SNew(SBox)
			.WidthOverride(InArgs._PopupWidth)
			.HeightOverride(InArgs._PopupHeight)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					SAssignNew(ParameterMenu, SGraphActionMenu)
					.OnActionSelected(this, &SGeneratorSourceParameterMenu::OnActionSelected)
					.OnCreateWidgetForAction(this, &SGeneratorSourceParameterMenu::OnCreateWidgetForAction)
					.OnCollectAllActions(this, &SGeneratorSourceParameterMenu::OnCollectAllActions)
					.AlphaSortItems(true)
					.AutoExpandActionMenu(true)
					.bAllowPreselectedItemActivation(true)
				]
			]
		]
	];
}

void SGeneratorSourceParameterMenu::OnCollectAllActions(FGraphActionListBuilderBase& OutAllActions)
{
	using namespace GeneratorSourceParameterMenuPrivate;

	const FString NoneString = FName().ToString();
	for (const TPair<FName, TArray<FAvailableSourceParameter>>& GroupPair : GroupedCandidates)
	{
		// Higher Grouping numbers render above lower ones, so the desired display order
		// (Default first, then Graph Inputs, then interface groups) needs Default to carry
		// the highest weight. Within a bucket AlphaSortItems(true) sorts by display name.
		int32 Grouping = 0;
		if (GroupPair.Key == DefaultGroupName)
		{
			Grouping = 1;
		}

		// Pre-split the interface name on dots so its segments live in the same
		// '|'-separated category space the param name's segments do. MetaSound interface
		// inputs are conventionally fully-qualified, so "Polyphony.Voice.Control.MIDI"
		// (interface) + "Polyphony.Voice.Control.MIDI.NoteNumber" (param) collapses into
		// a single Polyphony > Voice > Control > MIDI expander chain. That keeps sibling
		// interfaces with shared roots (e.g. .MIDI and .WavePlayer) fused at the top.
		TArray<FString> InterfaceParts;
		GroupPair.Key.ToString().ParseIntoArray(InterfaceParts, TEXT("."));
		InterfaceParts.RemoveAll([&NoneString](const FString& Part) { return Part == NoneString; });

		for (const FAvailableSourceParameter& Entry : GroupPair.Value)
		{
			// ParamPack is a MetaSound-internal interface input that ferries opaque
			// key/value blobs. It has no useful UX as a Subsonic parameter row.
			if (Entry.ParamName == ParamPackName)
			{
				continue;
			}

			TArray<FString> ParamParts;
			Entry.ParamName.ToString().ParseIntoArray(ParamParts, TEXT("."));

			// If the param name already starts with every segment of the interface name,
			// drive the tree from the param name alone so we don't re-emit the prefix as
			// its own wrapping expander. Otherwise prepend the interface segments so
			// orphan inputs still appear under their owning interface.
			bool bParamHasInterfacePrefix = !InterfaceParts.IsEmpty() && ParamParts.Num() > InterfaceParts.Num();
			if (bParamHasInterfacePrefix)
			{
				for (int32 PrefixIndex = 0; PrefixIndex < InterfaceParts.Num(); ++PrefixIndex)
				{
					if (ParamParts[PrefixIndex] != InterfaceParts[PrefixIndex])
					{
						bParamHasInterfacePrefix = false;
						break;
					}
				}
			}

			TArray<FString> CategorySegments;
			if (!InterfaceParts.IsEmpty())
			{
				if (bParamHasInterfacePrefix)
				{
					CategorySegments = ParamParts;
					CategorySegments.Pop();
				}
				else
				{
					CategorySegments = InterfaceParts;
					for (int32 PartIndex = 0; PartIndex + 1 < ParamParts.Num(); ++PartIndex)
					{
						CategorySegments.Add(ParamParts[PartIndex]);
					}
				}
			}

			// The interface name is already the parent expander chain in the menu, so
			// each row's label should be just the leaf segment of the parameter name,
			// not the qualified ParamName and not Info.DisplayName, which interfaces
			// frequently populate with the same fully-qualified path. SplitName splits
			// on the last namespace delimiter; for bare names (Default group, loose-leaf
			// graph inputs) Leaf == ParamName so the unqualified rows still render
			// correctly.
			FName Leaf;
			{
				FName Namespace;
				Audio::FParameterPath::SplitName(Entry.ParamName, Namespace, Leaf);
			}
			const FText MenuDescription = FText::FromName(Leaf);

			const FString CategoryPath = FString::Join(CategorySegments, TEXT("|"));
			const FText Category = CategoryPath.IsEmpty() ? FText::GetEmpty() : FText::FromString(CategoryPath);

			TSharedPtr<FSetSubsonicParameterAction> Action = MakeShared<FSetSubsonicParameterAction>(
				Category,
				MenuDescription,
				Entry.Info.Description,
				Grouping,
				Entry);
			OutAllActions.AddAction(Action);
		}
	}
}

TSharedRef<SWidget> SGeneratorSourceParameterMenu::OnCreateWidgetForAction(FCreateWidgetForActionData* InCreateData)
{
	using namespace GeneratorSourceParameterMenuPrivate;

	check(InCreateData);
	InCreateData->bHandleMouseButtonDown = false;

	FName DataTypeName = NAME_None;
	if (InCreateData->Action.IsValid() && InCreateData->Action->GetTypeId() == FSetSubsonicParameterAction::StaticGetTypeId())
	{
		const TSharedPtr<FSetSubsonicParameterAction> Action = StaticCastSharedPtr<FSetSubsonicParameterAction>(InCreateData->Action);
		DataTypeName = Action->Candidate.DataType;
	}

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(5.0f, 0.0f, 4.0f, 0.0f)
		[
			BuildDataTypeIconWidget(DataTypeName)
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		[
			SNew(SGraphPaletteItem, InCreateData)
		];
}

void SGeneratorSourceParameterMenu::OnActionSelected(const TArray<TSharedPtr<FEdGraphSchemaAction>>& SelectedActions, ESelectInfo::Type SelectInfo)
{
	using namespace GeneratorSourceParameterMenuPrivate;

	// Ignore programmatic selection that fires during keyboard nav / filter changes; only
	// commit on click or Enter.
	if (SelectInfo != ESelectInfo::OnMouseClick && SelectInfo != ESelectInfo::OnKeyPress)
	{
		return;
	}

	if (SelectedActions.IsEmpty() || !SelectedActions[0].IsValid())
	{
		return;
	}

	if (SelectedActions[0]->GetTypeId() != FSetSubsonicParameterAction::StaticGetTypeId())
	{
		return;
	}

	const TSharedPtr<FSetSubsonicParameterAction> Action = StaticCastSharedPtr<FSetSubsonicParameterAction>(SelectedActions[0]);

	// Dismiss before firing so reentrant work (RequestForceRefresh, etc.) doesn't race the
	// dismissal animation.
	FSlateApplication::Get().DismissAllMenus();
	OnParameterSelectedDelegate.ExecuteIfBound(Action->Candidate.ParamName);
}

#undef LOCTEXT_NAMESPACE
