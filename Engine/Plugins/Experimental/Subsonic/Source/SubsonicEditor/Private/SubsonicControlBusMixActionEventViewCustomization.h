// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioDefines.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "SubsonicActionEventViewCustomization.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/Views/STableRow.h"

class FDragDropEvent;
class FScopedTransaction;
class SWidget;
class USoundControlBus;
class USoundControlBusMix;
struct FAssetData;

namespace UE::Subsonic::Core
{
	struct FSubsonicEventCollectionDefinition;
} // namespace UE::Subsonic::Core

// Activate Mix card helpers; they edit the mix, never the action.
namespace UE::Subsonic::Editor::ControlBusMixCardModel
{
	// How a stage's fader maps its travel to the bus parameter's units.
	enum class EFaderScale : uint8
	{
		// Decibels, for a Volume parameter.
		Volume,

		// Hertz on a logarithmic track, for a frequency or filter parameter.
		Frequency,

		// The parameter's units on a linear track, or the normalized value for a bus without a parameter.
		Linear
	};

	// The stage fields the card edits.
	enum class EStageField : uint8
	{
		// TargetValue, read and written in the bus parameter's units.
		Target,
		AttackTime,
		ReleaseTime
	};

	struct FFaderSpec
	{
		EFaderScale Scale = EFaderScale::Linear;

		// The parameter's range in its units, from its normalized limits. Typed values may use all of it.
		float UnitMin = 0.0f;
		float UnitMax = 1.0f;

		// The top of the fader: 0 dB for volume, so a boost is typed; UnitMax otherwise.
		float SliderMax = 1.0f;

		int32 FractionalDigits = 2;

		FText Units;

		bool Matches(const FFaderSpec& Other) const
		{
			const bool bSameRange = UnitMin == Other.UnitMin && UnitMax == Other.UnitMax && SliderMax == Other.SliderMax;
			return Scale == Other.Scale && bSameRange && Units.EqualTo(Other.Units);
		}
	};

	// Adds a stage for Bus at its default value. False if it has one or the mix isn't writable.
	bool AddStage(USoundControlBusMix& Mix, USoundControlBus& Bus);

	// Replaces InstancedMix's Duration, Retrigger and stages with Asset's in one transaction. Keeps no link to Asset.
	// False if InstancedMix is Asset or isn't writable.
	bool CopyFromAsset(USoundControlBusMix& InstancedMix, const USoundControlBusMix& Asset);

	// Creates a mix asset in the package PackageName with Source's Duration, Retrigger and stages, not linked to Source.
	// Null when the package already holds an object of that name.
	USoundControlBusMix* CreateMixAsset(const USoundControlBusMix& Source, const FString& PackageName);

	// Switches an Activate Mix or a Deactivate Mix between an asset and an instanced mix, inside the edit's transaction: an
	// Activate's new mix copies the asset; a Deactivate keeps its mix name or takes the only one.
	void SetMixInstanced(USubsonicEventCollection& Collection, Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, bool bInstanced);

	// Whether Mix is a subobject, as an instanced mix is, rather than an asset.
	bool IsSubobjectMix(const USoundControlBusMix& Mix);

	// "3 stages".
	FText GetCollapsedSummary(const USoundControlBusMix& Mix);

	FFaderSpec GetFaderSpec(const USoundControlBus* Bus);

	// The tooltip the mix asset's Details panel shows for a property of the mix, a stage or a stage's value.
	FText GetMixToolTip(FName PropertyName);

	// "Lasts 4 s", or "Lasts until deactivated" for an untimed mix.
	FText GetLifetimeLabel(const USoundControlBusMix& Mix);

	// Package names of the assets other than ExcludedPackage that reference Mix, from the asset registry.
	TArray<FName> GetOtherReferencers(const USoundControlBusMix& Mix, FName ExcludedPackage);

	// Why a mixer view over Mix takes no edits, or empty when it does. A null Mix on an editable row is read-only with no reason to show.
	FText GetReadOnlyReason(const USoundControlBusMix* Mix, bool bIsRowReadOnly);

	// Whether Mix already has a stage for the bus asset. Compares paths, so nothing loads.
	bool HasStageFor(const USoundControlBusMix& Mix, const FAssetData& BusAsset);

	// Whether Mix is cooked or lives under the engine directory. A transient mix is neither.
	bool IsEngineContent(const USoundControlBusMix& Mix);

	// Whether Mix is active on the device. False for INDEX_NONE, a device that is gone, or one without modulation.
	bool IsMixActiveOnDevice(const USoundControlBusMix& Mix, ::Audio::FDeviceId DeviceId);

	// Whether a mixer view over Mix takes edits: a mix is set, the row is not read-only (inherited), and the mix is writable.
	bool IsMixerViewEditable(const USoundControlBusMix* Mix, bool bIsRowReadOnly);

	// Whether Asset is a USoundControlBus. Reads only the class, so nothing loads.
	bool IsBusAsset(const FAssetData& Asset);

	// Whether Asset is a USoundControlBusMix. Reads only the class, so nothing loads.
	bool IsMixAsset(const FAssetData& Asset);

	// Whether the cached source control state has Mix checked out elsewhere or out of date. False for an instanced mix,
	// which follows its collection.
	bool IsLockedBySourceControl(const USoundControlBusMix& Mix);

	// Whether card edits may write Mix: neither engine content nor locked by source control.
	bool IsMixWritable(const USoundControlBusMix& Mix);

	// The field's value, Target in the bus parameter's units. Zero for an index outside the stages.
	float ReadStageField(const USoundControlBusMix& Mix, int32 StageIndex, EStageField Field);

	// Removes the stage at StageIndex in one transaction.
	bool RemoveStage(USoundControlBusMix& Mix, int32 StageIndex);

	// Sets the mix's Duration in one transaction; negative keeps it on until deactivated. Returns whether it wrote.
	bool SetMixDuration(USoundControlBusMix& Mix, double Duration);

	// Sets whether reactivating the mix restarts its attack, in one transaction. Returns whether it wrote.
	bool SetMixRetrigger(USoundControlBusMix& Mix, bool bRetrigger);

	// Points the stage at Bus in one transaction, resetting its value if the parameter type changes. False for a bus
	// another stage has.
	bool SetStageBus(USoundControlBusMix& Mix, int32 StageIndex, USoundControlBus& Bus);

	// Writes Value to the field in one transaction. Returns whether it wrote.
	bool SetStageField(USoundControlBusMix& Mix, int32 StageIndex, EStageField Field, float Value);

	// One drag on a stage field as one transaction, committed on Commit or destruction.
	class FStageFieldGesture
	{
	public:
		UE_NONCOPYABLE(FStageFieldGesture);

		FStageFieldGesture(USoundControlBusMix& InMix, int32 InStageIndex, EStageField InField);
		~FStageFieldGesture();

		EStageField GetField() const
		{
			return Field;
		}

		void Update(float Value);

		// Returns whether the gesture wrote anything.
		bool Commit(float Value);

	private:
		bool Write(float Value, bool bIsInteractive);

		TWeakObjectPtr<USoundControlBusMix> Mix;
		int32 StageIndex = INDEX_NONE;
		EStageField Field = EStageField::Target;
		TUniquePtr<FScopedTransaction> Transaction;
	};
} // namespace UE::Subsonic::Editor::ControlBusMixCardModel

namespace UE::Subsonic::Editor
{
	// Event views for the Activate Mix and Deactivate Mix actions.
	class FControlBusMixActionEventViewCustomization : public ISubsonicActionEventViewCustomization
	{
	public:
		static TSharedRef<ISubsonicActionEventViewCustomization> MakeActivateInstance();
		static TSharedRef<ISubsonicActionEventViewCustomization> MakeDeactivateInstance();

		explicit FControlBusMixActionEventViewCustomization(bool bInIsActivate);

		// Sets the action's asset in one Structural edit, switching an instanced source to Asset.
		static void SetMix(const FActionEventViewContext& Context, USoundControlBusMix* Mix);

		// Switches the action between an asset and an instanced mix in one Structural edit; an instanced action left unnamed
		// is asked for a name.
		static void SetInstanced(const FActionEventViewContext& Context, bool bInstanced);

		// Copies Asset's Duration, Retrigger and stages into Activate Mix's instanced mix in one transaction, with a
		// notification.
		static void CopyInstancedMixFromAsset(const FActionEventViewContext& Context, const USoundControlBusMix& Asset);

		// Asks for a location, then creates a new, unsaved asset from a copy of Activate Mix's instanced mix. The action keeps its
		// instanced mix, which isn't linked to the asset.
		static void CreateAssetFromInstancedMix(const FActionEventViewContext& Context);

		// ISubsonicActionEventViewCustomization
		virtual FReply AcceptRowDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context) override;
		virtual TSharedRef<SWidget> BuildBody(const FActionEventViewContext& Context) override;
		virtual TSharedRef<SWidget> BuildCollapsedSummary(const FActionEventViewContext& Context) override;
		virtual TSharedRef<SWidget> BuildRowPrefix(const FActionEventViewContext& Context) override;
		virtual TSharedRef<SWidget> BuildRowExtension(const FActionEventViewContext& Context) override;
		virtual TOptional<EItemDropZone> CanAcceptRowDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context) const override;
		virtual bool HasBody(const FActionEventViewContext& Context) const override;
		virtual bool ShowsDisplayInfo(const FActionEventViewContext& Context) const override;

	private:
		bool bIsActivate = true;
	};
} // namespace UE::Subsonic::Editor
