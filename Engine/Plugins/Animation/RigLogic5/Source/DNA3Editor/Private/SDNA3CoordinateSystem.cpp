// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SDNA3CoordinateSystem.h"

#include "DNA3CoordinateSystem.h"
#include "DNA3DetailRows.h"
#include "Layout/Geometry.h"
#include "Layout/Margin.h"
#include "Layout/Visibility.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/StyleColors.h"
#include "Types/SlateEnums.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SDNA3CoordinateSystem"

const FName SDNA3CoordinateSystem::WidgetTag(TEXT("DNA3CoordinateSystem"));
const FName SDNA3CoordinateSystem::ComboTag(TEXT("DNA3CoordinateSystem.Combo"));
const FName SDNA3CoordinateSystem::ApplyTag(TEXT("DNA3CoordinateSystem.Apply"));
const FName SDNA3CoordinateSystem::ResetTag(TEXT("DNA3CoordinateSystem.Reset"));
const FName SDNA3CoordinateSystem::RotationSequenceTag(TEXT("DNA3CoordinateSystem.RotationSequence"));
const FName SDNA3CoordinateSystem::RefusalTag(TEXT("DNA3CoordinateSystem.Refusal"));

namespace UE::DNA3Editor::Private
{
	// A member's property: the struct's reflection lists them in the order EDNA3CoordinateSystemMember names
	// them, each an enumeration of one byte, and among them RotationSequence, which is no request.
	static const FEnumProperty* PropertyOf(EDNA3CoordinateSystemMember Member)
	{
		static const TArray<const FEnumProperty*> Properties = []()
		{
			TArray<const FEnumProperty*> Reflected;
			for (TFieldIterator<FProperty> Property(FDNA3CoordinateSystem::StaticStruct()); Property; ++Property)
			{
				const FEnumProperty* Enumeration = CastFieldChecked<FEnumProperty>(*Property);
				check(Enumeration->GetElementSize() == sizeof(uint8));
				if (Enumeration->GetFName() != GET_MEMBER_NAME_CHECKED(FDNA3CoordinateSystem, RotationSequence))
				{
					Reflected.Add(Enumeration);
				}
			}
			check(Reflected.Num() == SDNA3CoordinateSystem::NumMembers);
			return Reflected;
		}();
		return Properties[static_cast<int32>(Member)];
	}
}

// Apply is enabled only for choices that differ from what the host holds and are not refused: refused while a
// member still shows "Multiple Values", where the host's verdict (OnValidate) refuses them, its reason shown,
// and where the three axes do not point along three different dimensions. The reason is Apply's tooltip and,
// while choices are pending, a line under the rows. A host that cannot be edited shows the combos disabled and
// no button. What the host holds is read at each tick: a host changed by anything but this widget (an undo,
// another editor of the same value) is taken up there and the choices discarded.
void SDNA3CoordinateSystem::Construct(const FArguments& InArgs)
{
	using namespace UE::DNA3Editor::Private;

	Held = InArgs._System;
	Editable = InArgs._IsEditable;
	OnApply = InArgs._OnApply;
	OnValidate = InArgs._OnValidate;
	ResetSystem = InArgs._ResetSystem;
	Font = FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont"));
	SetTag(WidgetTag);

	for (int32 Member = 0; Member < NumMembers; ++Member)
	{
		// The last enumerator is the generated maximum.
		const UEnum* Enum = PropertyOf(static_cast<EDNA3CoordinateSystemMember>(Member))->GetEnum();
		for (int32 Index = 0; Index + 1 < Enum->NumEnums(); ++Index)
		{
			Options[Member].Add(MakeShared<uint8>(static_cast<uint8>(Enum->GetValueByIndex(Index))));
		}
	}

	// A details view's rows: each grid row over a row's background, the last column taking the width the cells leave.
	constexpr int32 NumColumns = 10;
	const TSharedRef<SGridPanel> Rows = SNew(SGridPanel).FillColumn(NumColumns - 1, 1.0f);
	for (int32 Row = 0; Row < 4; ++Row)
	{
		const TSharedRef<SWidget> Background = UE::DNA3Editor::MakeDetailRow(SNullWidget::NullWidget, 0.0f);
		if (Row == 2)
		{
			// The rotation sequence's row shows where its cells do.
			Background->SetVisibility(TAttribute<EVisibility>::CreateLambda([this]() { return OnValidate.IsBound() ? EVisibility::Visible : EVisibility::Collapsed; }));
		}
		Rows->AddSlot(0, Row, SGridPanel::Layer(-1)).ColumnSpan(NumColumns)
		[
			Background
		];
	}
	const auto AddLabel = [this, &Rows](int32 Column, int32 Row, const FText& Text, const FText& Tip)
	{
		Rows->AddSlot(Column, Row).VAlign(VAlign_Center).Padding(Column == 0 ? UE::DNA3Editor::DetailNamePadding(0.0f) : FMargin(0.0f, 2.0f, 4.0f, 2.0f))
		[
			SNew(STextBlock).Text(Text).Font(Font).ToolTipText(Tip)
		];
	};
	const auto AddCombo = [this, &Rows](int32 Column, int32 Row, EDNA3CoordinateSystemMember Member)
	{
		Rows->AddSlot(Column, Row).VAlign(VAlign_Center).Padding(0.0f, 2.0f, 10.0f, 2.0f)
		[
			MakeCombo(Member)
		];
	};
	const FText Letters[] = {LOCTEXT("X", "X"), LOCTEXT("Y", "Y"), LOCTEXT("Z", "Z")};
	const EDNA3CoordinateSystemMember Axes[] = {EDNA3CoordinateSystemMember::XAxis, EDNA3CoordinateSystemMember::YAxis, EDNA3CoordinateSystemMember::ZAxis};
	const EDNA3CoordinateSystemMember Rotations[] = {EDNA3CoordinateSystemMember::XRotation, EDNA3CoordinateSystemMember::YRotation, EDNA3CoordinateSystemMember::ZRotation};

	const FText AxesTip = LOCTEXT("AxesTip", "The direction each axis points in. The three axes must use three different dimensions: left or right, up or down, front or back.");
	const FText RotationsTip = LOCTEXT("RotationsTip", "The direction a positive rotation about each axis turns in.");
	AddLabel(0, 0, LOCTEXT("Axes", "Axes"), AxesTip);
	AddLabel(0, 1, LOCTEXT("Rotations", "Rotations"), RotationsTip);
	// Row by row: the combos stand in the widget in the members' order.
	for (int32 Letter = 0; Letter < 3; ++Letter)
	{
		AddLabel(1 + 2 * Letter, 0, Letters[Letter], AxesTip);
		AddCombo(2 + 2 * Letter, 0, Axes[Letter]);
	}
	for (int32 Letter = 0; Letter < 3; ++Letter)
	{
		AddLabel(1 + 2 * Letter, 1, Letters[Letter], RotationsTip);
		AddCombo(2 + 2 * Letter, 1, Rotations[Letter]);
	}

	Rows->AddSlot(7, 0).VAlign(VAlign_Center).Padding(0.0f, 2.0f, 4.0f, 2.0f)
	[
		SNew(SButton)
		.Tag(ApplyTag)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.Visibility_Lambda([this]() { return IsEditable() ? EVisibility::Visible : EVisibility::Collapsed; })
		.IsEnabled(this, &SDNA3CoordinateSystem::CanApply)
		.ToolTipText(this, &SDNA3CoordinateSystem::GetApplyToolTip)
		.OnClicked(this, &SDNA3CoordinateSystem::Apply)
		[
			SNew(STextBlock).Text(LOCTEXT("Apply", "Apply")).Font(Font)
		]
	];
	Rows->AddSlot(8, 0).VAlign(VAlign_Center)
	[
		SNew(SButton)
		.Tag(ResetTag)
		.ButtonStyle(FAppStyle::Get(), "SimpleButton")
		.ContentPadding(FMargin(2.0f))
		.Visibility_Lambda([this]() { return !ResetSystem.IsSet() || !IsEditable() ? EVisibility::Collapsed : CanReset() ? EVisibility::Visible : EVisibility::Hidden; })
		.ToolTipText(LOCTEXT("ResetTip", "Reset the coordinate system and discard pending changes"))
		.OnClicked(this, &SDNA3CoordinateSystem::Reset)
		[
			SNew(SImage)
			.Image(FAppStyle::GetBrush("PropertyWindow.DiffersFromDefault"))
			.ColorAndOpacity(FSlateColor::UseForeground())
		]
	];

	Rows->AddSlot(0, 2).VAlign(VAlign_Center).Padding(UE::DNA3Editor::DetailNamePadding(0.0f))
	[
		SNew(STextBlock)
		.Text(LOCTEXT("RotationSequence", "Rotation Sequence"))
		.Font(Font)
		.Visibility_Lambda([this]() { return OnValidate.IsBound() ? EVisibility::Visible : EVisibility::Collapsed; })
	];
	Rows->AddSlot(1, 2).ColumnSpan(8).VAlign(VAlign_Center).HAlign(HAlign_Left).Padding(0.0f, 2.0f)
	[
		// Read-only: the library takes one sequence for a system, so there is nothing to choose.
		SNew(SEditableTextBox)
		.Tag(RotationSequenceTag)
		.IsReadOnly(true)
		.Font(Font)
		.MinDesiredWidth(48.0f)
		.Text_Lambda([this]() { return Verdict.RotationSequence; })
		.Visibility_Lambda([this]() { return OnValidate.IsBound() ? EVisibility::Visible : EVisibility::Collapsed; })
		.ToolTipText(LOCTEXT("RotationSequenceTip", "The rotation sequence the stored rig declares in the chosen coordinate system. DNA3 detects it from the rig's own sequence and the axes chosen; no other sequence converts exactly."))
	];

	AddLabel(0, 3, LOCTEXT("FaceWinding", "Face Winding"), LOCTEXT("FaceWindingTip", "The order a face's vertices run in, seen from outside the surface."));
	Rows->AddSlot(1, 3).ColumnSpan(8).VAlign(VAlign_Center).HAlign(HAlign_Left).Padding(0.0f, 2.0f)
	[
		MakeCombo(EDNA3CoordinateSystemMember::FaceWinding)
	];

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			Rows
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f, 0.0f, 0.0f)
		[
			SNew(STextBlock)
			.Tag(RefusalTag)
			.AutoWrapText(true)
			.Font(Font)
			.ColorAndOpacity(FStyleColors::Error)
			.Text(this, &SDNA3CoordinateSystem::GetRefusal)
			.Visibility_Lambda([this]() { return IsEditable() && HasPendingChanges() && !GetRefusal().IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
		]
	];

	DiscardStaged();
}

void SDNA3CoordinateSystem::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (!(Held.Get() == Synced))
	{
		DiscardStaged();
	}
}

TSharedRef<SWidget> SDNA3CoordinateSystem::MakeCombo(EDNA3CoordinateSystemMember Member)
{
	using namespace UE::DNA3Editor::Private;

	const UEnum* Enum = PropertyOf(Member)->GetEnum();
	return SAssignNew(Combos[static_cast<int32>(Member)], FCombo)
		.Tag(ComboTag)
		.IsEnabled(this, &SDNA3CoordinateSystem::IsEditable)
		.OptionsSource(&Options[static_cast<int32>(Member)])
		.OnSelectionChanged_Lambda([this, Member](FOption Chosen, ESelectInfo::Type)
		{
			if (Chosen.IsValid() && !bSelectingStaged)
			{
				Choose(Member, *Chosen);
			}
		})
		.OnGenerateWidget_Lambda([this, Enum](FOption Option) -> TSharedRef<SWidget>
		{
			return SNew(STextBlock).Text(Enum->GetDisplayNameTextByValue(*Option)).Font(Font);
		})
		[
			SNew(STextBlock).Text(this, &SDNA3CoordinateSystem::GetStagedText, Member).Font(Font)
		];
}

void SDNA3CoordinateSystem::Choose(EDNA3CoordinateSystemMember Member, uint8 Value)
{
	if (!IsEditable() || !Options[static_cast<int32>(Member)].ContainsByPredicate([Value](const FOption& Option) { return *Option == Value; }))
	{
		return;
	}
	SetMember(&Staged, Member, Value);
	Indeterminate &= static_cast<uint8>(~FDNA3CoordinateSystemHeld::BitOf(Member));
	SelectStagedInCombos();
	Revalidate();
}

void SDNA3CoordinateSystem::DiscardStaged()
{
	Synced = Held.Get();
	Staged = Synced.System;
	Indeterminate = Synced.MultipleValues;
	SelectStagedInCombos();
	Revalidate();
}

void SDNA3CoordinateSystem::Revalidate()
{
	Verdict = OnValidate.IsBound() && Indeterminate == 0 ? OnValidate.Execute(Staged) : FDNA3CoordinateSystemVerdict();
}

const FDNA3CoordinateSystem& SDNA3CoordinateSystem::GetStaged() const
{
	return Staged;
}

bool SDNA3CoordinateSystem::HasPendingChanges() const
{
	for (int32 Index = 0; Index < NumMembers; ++Index)
	{
		// A member not chosen yet changes nothing; one chosen where the host's objects disagree changes some.
		const EDNA3CoordinateSystemMember Member = static_cast<EDNA3CoordinateSystemMember>(Index);
		const uint8 Bit = FDNA3CoordinateSystemHeld::BitOf(Member);
		if ((Indeterminate & Bit) == 0 && ((Synced.MultipleValues & Bit) != 0 || GetMember(Staged, Member) != GetMember(Synced.System, Member)))
		{
			return true;
		}
	}
	return false;
}

FText SDNA3CoordinateSystem::GetRefusal() const
{
	if (Indeterminate != 0)
	{
		return LOCTEXT("Indeterminate", "Each entry showing Multiple Values needs a choice.");
	}
	const bool bSpans = SpansThreeDimensions(Staged);
	const FText Rule = LOCTEXT("InvalidAxes", "Each axis must use a different spatial dimension (Left/Right, Up/Down, Front/Back).");
	if (Verdict.Refusal.IsEmpty())
	{
		return bSpans ? FText::GetEmpty() : Rule;
	}
	// The rule is said beside the host's reason where it explains it.
	return bSpans ? Verdict.Refusal : FText::Format(LOCTEXT("RefusalAndRule", "{0}. {1}"), Verdict.Refusal, Rule);
}

bool SDNA3CoordinateSystem::CanApply() const
{
	return IsEditable() && GetRefusal().IsEmpty() && HasPendingChanges();
}

FText SDNA3CoordinateSystem::GetApplyToolTip() const
{
	const FText Refusal = GetRefusal();
	if (!Refusal.IsEmpty())
	{
		return Refusal;
	}
	return HasPendingChanges() ? LOCTEXT("ApplyTip", "Apply coordinate system changes") : LOCTEXT("NoChangesTip", "No pending changes");
}

bool SDNA3CoordinateSystem::CanReset() const
{
	if (!ResetSystem.IsSet() || !IsEditable())
	{
		return false;
	}
	return HasPendingChanges() || Synced.MultipleValues != 0 || !(Synced.System == *ResetSystem);
}

bool SDNA3CoordinateSystem::SpansThreeDimensions(const FDNA3CoordinateSystem& System)
{
	// Left and right, up and down, front and back are consecutive enumerators.
	const int32 X = static_cast<int32>(System.XAxis) / 2;
	const int32 Y = static_cast<int32>(System.YAxis) / 2;
	const int32 Z = static_cast<int32>(System.ZAxis) / 2;
	return X < 3 && Y < 3 && Z < 3 && X != Y && X != Z && Y != Z;
}

uint8 SDNA3CoordinateSystem::GetMember(const FDNA3CoordinateSystem& System, EDNA3CoordinateSystemMember Member)
{
	return *UE::DNA3Editor::Private::PropertyOf(Member)->ContainerPtrToValuePtr<uint8>(&System);
}

void SDNA3CoordinateSystem::SetMember(FDNA3CoordinateSystem* System, EDNA3CoordinateSystemMember Member, uint8 Value)
{
	check(System != nullptr);
	*UE::DNA3Editor::Private::PropertyOf(Member)->ContainerPtrToValuePtr<uint8>(System) = Value;
}

FName SDNA3CoordinateSystem::GetMemberName(EDNA3CoordinateSystemMember Member)
{
	return UE::DNA3Editor::Private::PropertyOf(Member)->GetFName();
}

void SDNA3CoordinateSystem::SelectStagedInCombos()
{
	bSelectingStaged = true;
	for (int32 Index = 0; Index < NumMembers; ++Index)
	{
		const TSharedPtr<FCombo>& Combo = Combos[Index];
		if (!Combo.IsValid())
		{
			continue;
		}
		const EDNA3CoordinateSystemMember Member = static_cast<EDNA3CoordinateSystemMember>(Index);
		const uint8 Value = GetMember(Staged, Member);
		const FOption* Option = Options[Index].FindByPredicate([Value](const FOption& Candidate) { return *Candidate == Value; });
		if ((Indeterminate & FDNA3CoordinateSystemHeld::BitOf(Member)) != 0 || Option == nullptr)
		{
			Combo->ClearSelection();
		}
		else
		{
			Combo->SetSelectedItem(*Option);
		}
	}
	bSelectingStaged = false;
}

bool SDNA3CoordinateSystem::IsEditable() const
{
	return Editable.Get(true);
}

FText SDNA3CoordinateSystem::GetStagedText(EDNA3CoordinateSystemMember Member) const
{
	using namespace UE::DNA3Editor::Private;

	return (Indeterminate & FDNA3CoordinateSystemHeld::BitOf(Member)) != 0
		? LOCTEXT("MultipleValues", "Multiple Values")
		: PropertyOf(Member)->GetEnum()->GetDisplayNameTextByValue(GetMember(Staged, Member));
}

FReply SDNA3CoordinateSystem::Apply()
{
	if (CanApply())
	{
		const FDNA3CoordinateSystem Applied = Staged;
		OnApply.ExecuteIfBound(Applied);
		DiscardStaged();
	}
	return FReply::Handled();
}

FReply SDNA3CoordinateSystem::Reset()
{
	if (CanReset())
	{
		if (Synced.MultipleValues != 0 || !(Synced.System == *ResetSystem))
		{
			OnApply.ExecuteIfBound(*ResetSystem);
		}
		DiscardStaged();
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
