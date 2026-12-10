// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DNA3Asset.h"
#include "DNA3CoordinateSystem.h"
#include "Delegates/Delegate.h"
#include "Fonts/SlateFontInfo.h"
#include "Input/Reply.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWidget.h"

struct FGeometry;
template <typename OptionType> class SComboBox;

// The members of FDNA3CoordinateSystem but RotationSequence, in its declaration order.
enum class EDNA3CoordinateSystemMember : uint8
{
	XAxis,
	YAxis,
	ZAxis,
	XRotation,
	YRotation,
	ZRotation,
	FaceWinding,
};

// A coordinate system as a host holds it, over one object or several.
struct FDNA3CoordinateSystemHeld
{
	bool operator==(const FDNA3CoordinateSystemHeld& Other) const
	{
		return System == Other.System && MultipleValues == Other.MultipleValues;
	}

	static constexpr uint8 BitOf(EDNA3CoordinateSystemMember Member)
	{
		return static_cast<uint8>(1u << static_cast<uint8>(Member));
	}

	FDNA3CoordinateSystem System;
	// A bit (BitOf) per member the host's objects hold different values of: it shows "Multiple
	// Values" and System's value of it means nothing.
	uint8 MultipleValues = 0;
};

// A host's word on a system.
struct FDNA3CoordinateSystemVerdict
{
	// Why the host refuses the system; empty where it does not.
	FText Refusal;
	// The rotation sequence a rig stored in the system declares; empty where there is none.
	FText RotationSequence;
};

// The one editor of a coordinate system, in the struct's rows: each axis's direction, each rotation's
// direction, the read-only rotation sequence, the face winding. Choices are staged until Apply hands the
// host every member as one change.
class SDNA3CoordinateSystem : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnApply, const FDNA3CoordinateSystem&);
	DECLARE_DELEGATE_RetVal_OneParam(FDNA3CoordinateSystemVerdict, FOnValidate, const FDNA3CoordinateSystem&);

	SLATE_BEGIN_ARGS(SDNA3CoordinateSystem)
		: _IsEditable(true)
	{
	}
		SLATE_ATTRIBUTE(FDNA3CoordinateSystemHeld, System)
		SLATE_ATTRIBUTE(bool, IsEditable)
		// Apply, and the reset: the host takes the system as one change.
		SLATE_EVENT(FOnApply, OnApply)
		// The host's verdict on choices that leave no member undetermined, asked when they change and at
		// Revalidate. Unbound, no rotation sequence is shown.
		SLATE_EVENT(FOnValidate, OnValidate)
		// Set, a reset arrow hands the host this system and discards the choices; it shows while the
		// host holds another system or choices are pending. Unset, the host's own reset stands in.
		SLATE_ARGUMENT(TOptional<FDNA3CoordinateSystem>, ResetSystem)
	SLATE_END_ARGS()

	DNA3EDITOR_API void Construct(const FArguments& InArgs);
	DNA3EDITOR_API virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	// A combo's choice: Value is the member's enumerator; any other value is ignored.
	DNA3EDITOR_API void Choose(EDNA3CoordinateSystemMember Member, uint8 Value);
	// The choices become what the host holds.
	DNA3EDITOR_API void DiscardStaged();
	// Asks the host's verdict on the choices again: what it validates them against has changed.
	DNA3EDITOR_API void Revalidate();

	DNA3EDITOR_API const FDNA3CoordinateSystem& GetStaged() const;
	DNA3EDITOR_API bool HasPendingChanges() const;
	// Why the choices cannot be applied; empty where they can, pending or not.
	DNA3EDITOR_API FText GetRefusal() const;
	DNA3EDITOR_API bool CanApply() const;
	// Apply's tooltip: the refusal, else whether there is something to apply.
	DNA3EDITOR_API FText GetApplyToolTip() const;
	bool CanReset() const;

	// The widget's own rule on a system's axes.
	DNA3EDITOR_API static bool SpansThreeDimensions(const FDNA3CoordinateSystem& System);

	// A member's enumerator as a number and its property's name, through the struct's reflection.
	static constexpr int32 NumMembers = 7;
	DNA3EDITOR_API static uint8 GetMember(const FDNA3CoordinateSystem& System, EDNA3CoordinateSystemMember Member);
	// System is required.
	DNA3EDITOR_API static void SetMember(FDNA3CoordinateSystem* System, EDNA3CoordinateSystemMember Member, uint8 Value);
	DNA3EDITOR_API static FName GetMemberName(EDNA3CoordinateSystemMember Member);

	// The tag the widget gives itself, whatever tag a host names, and those of the widgets in it
	// that carry the state: the combos in the members' order, the Apply button, the reset arrow,
	// the rotation sequence field and the line under the rows.
	DNA3EDITOR_API static const FName WidgetTag;
	DNA3EDITOR_API static const FName ComboTag;
	DNA3EDITOR_API static const FName ApplyTag;
	DNA3EDITOR_API static const FName ResetTag;
	DNA3EDITOR_API static const FName RotationSequenceTag;
	DNA3EDITOR_API static const FName RefusalTag;

private:
	using FOption = TSharedPtr<uint8>;
	using FCombo = SComboBox<FOption>;

	TSharedRef<SWidget> MakeCombo(EDNA3CoordinateSystemMember Member);
	void SelectStagedInCombos();
	bool IsEditable() const;
	FText GetStagedText(EDNA3CoordinateSystemMember Member) const;
	FReply Apply();
	FReply Reset();

	TAttribute<FDNA3CoordinateSystemHeld> Held;
	TAttribute<bool> Editable;
	FOnApply OnApply;
	FOnValidate OnValidate;
	TOptional<FDNA3CoordinateSystem> ResetSystem;

	// What the host held when it was last read: at a tick, and when the choices were taken from it.
	FDNA3CoordinateSystemHeld Synced;
	FDNA3CoordinateSystem Staged;
	// A bit per member still showing "Multiple Values".
	uint8 Indeterminate = 0;
	FDNA3CoordinateSystemVerdict Verdict;

	// Each member's enumerators.
	TArray<FOption> Options[NumMembers];
	TSharedPtr<FCombo> Combos[NumMembers];
	// Set while SelectStagedInCombos selects: a combo's selection then is no choice of a person.
	bool bSelectingStaged = false;
	FSlateFontInfo Font;
};

static_assert(static_cast<int32>(EDNA3CoordinateSystemMember::FaceWinding) + 1 == SDNA3CoordinateSystem::NumMembers);
