// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicControlBusMixActionEventViewCustomization.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AudioModulation.h"
#include "ContentBrowserDelegates.h"
#include "ContentBrowserModule.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IContentBrowserSingleton.h"
#include "Input/DragAndDrop.h"
#include "InputCoreTypes.h"
#include "Internationalization/Internationalization.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Layout/Visibility.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ScopedTransaction.h"
#include "SoundControlBus.h"
#include "SoundControlBusMix.h"
#include "SoundModulationParameter.h"
#include "SSubsonicAssetSlot.h"
#include "SSubsonicControlBusMixerView.h"
#include "SSubsonicSourceDropdown.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateIconFinder.h"
#include "Styling/SlateStyleRegistry.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicControlBusMixActionEventViewCustomization"


namespace UE::Subsonic::Editor::ControlBusMixCardModel
{
	namespace ControlBusMixCardModelPrivate
	{
		// A write closer than this fraction of the fader's range to the stored value is a round trip, not an edit.
		constexpr float UnitPrecisionFraction = 1.0e-5f;
		constexpr float TimePrecisionSeconds = 1.0e-4f;

		FArrayProperty* FindMixStagesProperty()
		{
			return FindFProperty<FArrayProperty>(USoundControlBusMix::StaticClass(), GET_MEMBER_NAME_CHECKED(USoundControlBusMix, MixStages));
		}

		FProperty* FindStageFieldProperty(EStageField Field)
		{
			const FArrayProperty* MixStagesProperty = FindMixStagesProperty();
			const FStructProperty* StageProperty = CastField<FStructProperty>(MixStagesProperty->Inner);
			const FStructProperty* ValueProperty = FindFProperty<FStructProperty>(StageProperty->Struct, GET_MEMBER_NAME_CHECKED(FSoundControlBusMixStage, Value));

			FName FieldName = GET_MEMBER_NAME_CHECKED(FSoundModulationMixValue, TargetValue);
			if (Field == EStageField::AttackTime)
			{
				FieldName = GET_MEMBER_NAME_CHECKED(FSoundModulationMixValue, AttackTime);
			}
			else if (Field == EStageField::ReleaseTime)
			{
				FieldName = GET_MEMBER_NAME_CHECKED(FSoundModulationMixValue, ReleaseTime);
			}

			return FindFProperty<FProperty>(ValueProperty->Struct, FieldName);
		}

		// Runs the mix's own change handling, which pushes it to every device it is active on and clamps a TargetValue or Bus change.
		void NotifyMixChanged(USoundControlBusMix& Mix, FProperty* Property, EPropertyChangeType::Type ChangeType)
		{
			const UObject* const TopLevelObjects[] = { &Mix };
			FPropertyChangedEvent Event(Property, ChangeType, TopLevelObjects);
			Event.SetActiveMemberProperty(FindMixStagesProperty());
			Mix.PostEditChangeProperty(Event);
		}

		// The same handling for a top-level mix property, such as Duration.
		void NotifyMixPropertyChanged(USoundControlBusMix& Mix, FName PropertyName)
		{
			FProperty* Property = FindFProperty<FProperty>(USoundControlBusMix::StaticClass(), PropertyName);
			const UObject* const TopLevelObjects[] = { &Mix };
			FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet, TopLevelObjects);
			Mix.PostEditChangeProperty(Event);
		}

		TRange<float> GetNormalizedLimits(const USoundModulationParameter& Parameter)
		{
			return Parameter.IsModulationParameterClamped() ? TRange<float>(0.0f, 1.0f) : Parameter.GetNormalizedLimits();
		}

		// Clamped to the parameter's limits, as the mix asset clamps a stored value.
		float UnitToNormalized(const USoundControlBus* Bus, float UnitValue)
		{
			const USoundModulationParameter* Parameter = Bus ? Bus->Parameter.Get() : nullptr;
			if (!Parameter)
			{
				return FMath::Clamp(UnitValue, 0.0f, 1.0f);
			}

			const TRange<float> Limits = GetNormalizedLimits(*Parameter);
			const float Normalized = Parameter->ConvertUnitToNormalized(UnitValue);
			return FMath::Clamp(Normalized, Limits.GetLowerBoundValue(), Limits.GetUpperBoundValue());
		}

		float NormalizedToUnit(const USoundControlBus* Bus, float NormalizedValue)
		{
			const USoundModulationParameter* Parameter = Bus ? Bus->Parameter.Get() : nullptr;
			return Parameter ? Parameter->ConvertNormalizedToUnit(NormalizedValue) : NormalizedValue;
		}

		bool IsWithinPrecision(const USoundControlBus* Bus, EStageField Field, float A, float B)
		{
			if (Field != EStageField::Target)
			{
				return FMath::IsNearlyEqual(A, B, TimePrecisionSeconds);
			}

			const FFaderSpec Spec = GetFaderSpec(Bus);
			const float Tolerance = FMath::Max(UE_SMALL_NUMBER, (Spec.UnitMax - Spec.UnitMin) * UnitPrecisionFraction);
			return FMath::IsNearlyEqual(A, B, Tolerance);
		}

		void StoreStageField(FSoundControlBusMixStage& Stage, EStageField Field, float Value)
		{
			if (Field == EStageField::Target)
			{
				Stage.Value.TargetValue = UnitToNormalized(Stage.Bus, Value);
			}
			else if (Field == EStageField::AttackTime)
			{
				Stage.Value.AttackTime = FMath::Max(0.0f, Value);
			}
			else
			{
				Stage.Value.ReleaseTime = FMath::Max(0.0f, Value);
			}
		}

		FText GetFieldTransactionText(EStageField Field)
		{
			if (Field == EStageField::AttackTime)
			{
				return LOCTEXT("SetStageAttack", "Set Mix Stage Attack");
			}

			if (Field == EStageField::ReleaseTime)
			{
				return LOCTEXT("SetStageRelease", "Set Mix Stage Release");
			}

			return LOCTEXT("SetStageValue", "Set Mix Stage Value");
		}
	} // namespace ControlBusMixCardModelPrivate

	bool AddStage(USoundControlBusMix& Mix, USoundControlBus& Bus)
	{
		using namespace ControlBusMixCardModelPrivate;

		if (!IsMixWritable(Mix))
		{
			return false;
		}

		const bool bHasStage = Algo::AnyOf(Mix.MixStages, [&Bus](const FSoundControlBusMixStage& Stage)
		{
			return Stage.Bus == &Bus;
		});
		if (bHasStage)
		{
			return false;
		}

		const float DefaultValue = Bus.GetDefaultNormalizedValue();

		const FScopedTransaction Transaction(LOCTEXT("AddStage", "Add Mix Stage"));
		Mix.Modify();
		FSoundControlBusMixStage& Stage = Mix.MixStages.Add_GetRef(FSoundControlBusMixStage(&Bus, DefaultValue));
#if WITH_EDITORONLY_DATA
		Stage.Value.TargetUnitValue = NormalizedToUnit(&Bus, DefaultValue);
#endif // WITH_EDITORONLY_DATA
		NotifyMixChanged(Mix, FindMixStagesProperty(), EPropertyChangeType::ArrayAdd);
		return true;
	}

	bool CopyFromAsset(USoundControlBusMix& InstancedMix, const USoundControlBusMix& Asset)
	{
		using namespace ControlBusMixCardModelPrivate;

		if (&InstancedMix == &Asset || !IsMixWritable(InstancedMix))
		{
			return false;
		}

		const FScopedTransaction Transaction(LOCTEXT("CopyMixFromAsset", "Copy Mix from Asset"));
		InstancedMix.Modify();
		ControlBusMixAction::CopyMixSettings(Asset, InstancedMix);
		NotifyMixChanged(InstancedMix, FindMixStagesProperty(), EPropertyChangeType::ValueSet);
		return true;
	}

	USoundControlBusMix* CreateMixAsset(const USoundControlBusMix& Source, const FString& PackageName)
	{
		const FString AssetName = FPackageName::GetLongPackageAssetName(PackageName);
		UPackage* Package = CreatePackage(*PackageName);
		if (FindObject<UObject>(Package, *AssetName))
		{
			return nullptr;
		}

		USoundControlBusMix* Mix = NewObject<USoundControlBusMix>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional);
		ControlBusMixAction::CopyMixSettings(Source, *Mix);
		FAssetRegistryModule::AssetCreated(Mix);
		Package->MarkPackageDirty();
		return Mix;
	}

	void SetMixInstanced(USubsonicEventCollection& Collection, Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, bool bInstanced)
	{
		const bool bIsActivate = ActionStruct.IsChildOf(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
		const bool bIsDeactivate = ActionStruct.IsChildOf(FSubsonicEventAction_ControlBusMixDeactivate::StaticStruct());
		if (!bIsActivate && !bIsDeactivate)
		{
			return;
		}

		FSubsonicEventAction_ControlBusMixBase& MixAction = static_cast<FSubsonicEventAction_ControlBusMixBase&>(Action);
		const USoundControlBusMix* PreviousMix = MixAction.GetMix();
		const UScriptStruct* SourceStruct = bInstanced ? FControlBusMixSource_Instanced::StaticStruct() : FControlBusMixSource_Asset::StaticStruct();
		MixAction.MixSource.InitializeAsScriptStruct(SourceStruct);

		// The new instanced mix starts as a copy of the asset it replaces.
		if (bInstanced && bIsActivate)
		{
			FSubsonicEventAction_ControlBusMixActivate& Activate = static_cast<FSubsonicEventAction_ControlBusMixActivate&>(Action);
			Activate.EnsureInstancedMix(Collection, PreviousMix);
		}

		// A Deactivate keeps a name an instanced mix has, takes the only one, or is left unnamed.
		if (bInstanced && bIsDeactivate)
		{
			FSubsonicEventAction_ControlBusMixDeactivate& Deactivate = static_cast<FSubsonicEventAction_ControlBusMixDeactivate&>(Action);
			const TArray<FName> InstancedMixNames = ControlBusMixAction::GetInstancedMixNames(Collection.GetDefinition());
			const bool bKeepsName = InstancedMixNames.Contains(Deactivate.GetMixHandleName());
			if (!bKeepsName)
			{
				Deactivate.SetMixHandleName(InstancedMixNames.Num() == 1 ? InstancedMixNames[0] : NAME_None);
			}
		}
	}

	bool IsSubobjectMix(const USoundControlBusMix& Mix)
	{
		return !Cast<UPackage>(Mix.GetOuter());
	}

	FText GetCollapsedSummary(const USoundControlBusMix& Mix)
	{
		return FText::Format(LOCTEXT("CollapsedSummaryFormat", "{0} {0}|plural(one=stage,other=stages)"), Mix.MixStages.Num());
	}

	FFaderSpec GetFaderSpec(const USoundControlBus* Bus)
	{
		using namespace ControlBusMixCardModelPrivate;

		FFaderSpec Spec;
		const USoundModulationParameter* Parameter = Bus ? Bus->Parameter.Get() : nullptr;
		if (!Parameter)
		{
			return Spec;
		}

		if (Parameter->IsA<USoundModulationParameterVolume>())
		{
			Spec.Scale = EFaderScale::Volume;
		}
		else if (Parameter->IsA<USoundModulationParameterFrequencyBase>())
		{
			Spec.Scale = EFaderScale::Frequency;
		}

		const TRange<float> Limits = GetNormalizedLimits(*Parameter);
		Spec.UnitMin = Parameter->ConvertNormalizedToUnit(Limits.GetLowerBoundValue());
		Spec.UnitMax = Parameter->ConvertNormalizedToUnit(Limits.GetUpperBoundValue());
		Spec.SliderMax = Spec.UnitMax;
#if WITH_EDITORONLY_DATA
		Spec.Units = Parameter->Settings.UnitDisplayName;
#endif // WITH_EDITORONLY_DATA

		if (Spec.Scale == EFaderScale::Volume)
		{
			Spec.SliderMax = FMath::Min(0.0f, Spec.UnitMax);
			Spec.FractionalDigits = 1;
			Spec.Units = Spec.Units.IsEmpty() ? LOCTEXT("DecibelUnits", "dB") : Spec.Units;
		}
		else if (Spec.Scale == EFaderScale::Frequency)
		{
			Spec.FractionalDigits = 0;
			Spec.Units = Spec.Units.IsEmpty() ? LOCTEXT("HertzUnits", "Hz") : Spec.Units;
		}
		return Spec;
	}

	TArray<FName> GetOtherReferencers(const USoundControlBusMix& Mix, FName ExcludedPackage)
	{
		TArray<FName> Referencers;

		// An instanced mix shares its collection's package.
		if (IsSubobjectMix(Mix))
		{
			return Referencers;
		}

		IAssetRegistry::GetChecked().GetReferencers(Mix.GetPackage()->GetFName(), Referencers);
		Referencers.Remove(ExcludedPackage);
		Referencers.Sort(FNameLexicalLess());
		return Referencers;
	}

	FText GetMixToolTip(FName PropertyName)
	{
		using namespace ControlBusMixCardModelPrivate;

		const FStructProperty* StageProperty = CastField<FStructProperty>(FindMixStagesProperty()->Inner);
		const FStructProperty* ValueProperty = FindFProperty<FStructProperty>(StageProperty->Struct, GET_MEMBER_NAME_CHECKED(FSoundControlBusMixStage, Value));
		const UStruct* Owners[] = { USoundControlBusMix::StaticClass(), StageProperty->Struct, ValueProperty->Struct };
		for (const UStruct* Owner : Owners)
		{
			if (const FProperty* Property = FindFProperty<FProperty>(Owner, PropertyName))
			{
				return Property->GetToolTipText();
			}
		}

		return FText::GetEmpty();
	}

	FText GetLifetimeLabel(const USoundControlBusMix& Mix)
	{
		return FText::Format(LOCTEXT("LifetimeLabelFormat", "Lasts {0}"), ControlBusMixAction::GetLifetimeText(Mix));
	}

	FText GetReadOnlyReason(const USoundControlBusMix* Mix, bool bIsRowReadOnly)
	{
		if (bIsRowReadOnly)
		{
			return LOCTEXT("ReadOnlyInherited", "Inherited. Edit it in the parent collection.");
		}

		if (!Mix)
		{
			return FText::GetEmpty();
		}

		if (IsEngineContent(*Mix))
		{
			return LOCTEXT("ReadOnlyEngineContent", "Engine or cooked content. Stages are read-only.");
		}

		if (IsLockedBySourceControl(*Mix))
		{
			return LOCTEXT("ReadOnlyLocked", "Checked out elsewhere or out of date. Sync or check out the mix to edit.");
		}

		return FText::GetEmpty();
	}

	bool HasStageFor(const USoundControlBusMix& Mix, const FAssetData& BusAsset)
	{
		const FSoftObjectPath BusPath = BusAsset.GetSoftObjectPath();
		return Algo::AnyOf(Mix.MixStages, [&BusPath](const FSoundControlBusMixStage& Stage)
		{
			return FSoftObjectPath(Stage.Bus) == BusPath;
		});
	}

	bool IsEngineContent(const USoundControlBusMix& Mix)
	{
		const UPackage* Package = Mix.GetPackage();
		if (Package == GetTransientPackage() || Package->HasAnyFlags(RF_Transient))
		{
			return false;
		}

		if (Package->HasAnyPackageFlags(PKG_Cooked))
		{
			return true;
		}

		FString Filename;
		if (!FPackageName::TryConvertLongPackageNameToFilename(Package->GetName(), Filename))
		{
			return false;
		}

		const FString FullFilename = FPaths::ConvertRelativePathToFull(Filename);
		const FString EngineDir = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
		return FPaths::IsUnderDirectory(FullFilename, EngineDir);
	}

	bool IsMixActiveOnDevice(const USoundControlBusMix& Mix, ::Audio::FDeviceId DeviceId)
	{
		if (DeviceId == INDEX_NONE)
		{
			return false;
		}

		AudioModulation::FAudioModulationManager* Manager = ControlBusMixAction::FindModulationManager(DeviceId);
		return Manager && Manager->IsBusMixActive(Mix);
	}

	bool IsMixerViewEditable(const USoundControlBusMix* Mix, bool bIsRowReadOnly)
	{
		return Mix && GetReadOnlyReason(Mix, bIsRowReadOnly).IsEmpty();
	}

	bool IsBusAsset(const FAssetData& Asset)
	{
		return Asset.IsInstanceOf<USoundControlBus>();
	}

	bool IsMixAsset(const FAssetData& Asset)
	{
		return Asset.IsInstanceOf<USoundControlBusMix>();
	}

	bool IsLockedBySourceControl(const USoundControlBusMix& Mix)
	{
		if (IsSubobjectMix(Mix))
		{
			return false;
		}

		ISourceControlModule& SourceControl = ISourceControlModule::Get();
		if (!SourceControl.IsEnabled())
		{
			return false;
		}

		const FSourceControlStatePtr State = SourceControl.GetProvider().GetState(Mix.GetPackage(), EStateCacheUsage::Use);
		if (!State.IsValid() || State->IsUnknown())
		{
			// An uncached state reads as current; ask for it so a later frame shows the real lock.
			SourceControl.QueueStatusUpdate(Mix.GetPackage());
			return false;
		}

		if (!State->IsSourceControlled())
		{
			return false;
		}

		return State->IsCheckedOutOther() || !State->IsCurrent();
	}

	bool IsMixWritable(const USoundControlBusMix& Mix)
	{
		return !IsEngineContent(Mix) && !IsLockedBySourceControl(Mix);
	}

	float ReadStageField(const USoundControlBusMix& Mix, int32 StageIndex, EStageField Field)
	{
		using namespace ControlBusMixCardModelPrivate;

		if (!Mix.MixStages.IsValidIndex(StageIndex))
		{
			return 0.0f;
		}

		const FSoundControlBusMixStage& Stage = Mix.MixStages[StageIndex];
		if (Field == EStageField::AttackTime)
		{
			return Stage.Value.AttackTime;
		}

		if (Field == EStageField::ReleaseTime)
		{
			return Stage.Value.ReleaseTime;
		}

		return NormalizedToUnit(Stage.Bus, Stage.Value.TargetValue);
	}

	bool RemoveStage(USoundControlBusMix& Mix, int32 StageIndex)
	{
		using namespace ControlBusMixCardModelPrivate;

		if (!Mix.MixStages.IsValidIndex(StageIndex) || !IsMixWritable(Mix))
		{
			return false;
		}

		const FScopedTransaction Transaction(LOCTEXT("RemoveStage", "Remove Mix Stage"));
		Mix.Modify();
		Mix.MixStages.RemoveAt(StageIndex);
		NotifyMixChanged(Mix, FindMixStagesProperty(), EPropertyChangeType::ArrayRemove);
		return true;
	}

	bool SetMixDuration(USoundControlBusMix& Mix, double Duration)
	{
		using namespace ControlBusMixCardModelPrivate;

		if (Mix.Duration == Duration || !IsMixWritable(Mix))
		{
			return false;
		}

		const FScopedTransaction Transaction(LOCTEXT("SetMixDuration", "Set Mix Duration"));
		Mix.Modify();
		Mix.Duration = Duration;
		NotifyMixPropertyChanged(Mix, GET_MEMBER_NAME_CHECKED(USoundControlBusMix, Duration));
		return true;
	}

	bool SetMixRetrigger(USoundControlBusMix& Mix, bool bRetrigger)
	{
		using namespace ControlBusMixCardModelPrivate;

		if (Mix.bRetriggerOnActivation == bRetrigger || !IsMixWritable(Mix))
		{
			return false;
		}

		const FScopedTransaction Transaction(LOCTEXT("SetMixRetrigger", "Set Mix Retrigger"));
		Mix.Modify();
		Mix.bRetriggerOnActivation = bRetrigger;
		NotifyMixPropertyChanged(Mix, GET_MEMBER_NAME_CHECKED(USoundControlBusMix, bRetriggerOnActivation));
		return true;
	}

	bool SetStageBus(USoundControlBusMix& Mix, int32 StageIndex, USoundControlBus& Bus)
	{
		using namespace ControlBusMixCardModelPrivate;

		if (!Mix.MixStages.IsValidIndex(StageIndex) || !IsMixWritable(Mix))
		{
			return false;
		}

		const bool bHasStage = Algo::AnyOf(Mix.MixStages, [&Bus](const FSoundControlBusMixStage& Stage)
		{
			return Stage.Bus == &Bus;
		});
		if (bHasStage)
		{
			return false;
		}

		const FScopedTransaction Transaction(LOCTEXT("SetStageBus", "Set Mix Stage Bus"));
		Mix.Modify();
		FSoundControlBusMixStage& Stage = Mix.MixStages[StageIndex];

		// A value on another parameter type means nothing here, so it starts from the new bus's default.
		const USoundModulationParameter* OldParameter = Stage.Bus ? Stage.Bus->Parameter.Get() : nullptr;
		const USoundModulationParameter* NewParameter = Bus.Parameter.Get();
		const UClass* OldParameterClass = OldParameter ? OldParameter->GetClass() : nullptr;
		const UClass* NewParameterClass = NewParameter ? NewParameter->GetClass() : nullptr;
		if (OldParameterClass != NewParameterClass)
		{
			Stage.Value.TargetValue = Bus.GetDefaultNormalizedValue();
		}
		Stage.Bus = &Bus;

		// The mix re-clamps the stage's value for the new bus's parameter when told the Bus changed.
		const FStructProperty* StageProperty = CastField<FStructProperty>(FindMixStagesProperty()->Inner);
		FProperty* BusProperty = FindFProperty<FProperty>(StageProperty->Struct, GET_MEMBER_NAME_CHECKED(FSoundControlBusMixStage, Bus));
		NotifyMixChanged(Mix, BusProperty, EPropertyChangeType::ValueSet);
		return true;
	}

	bool SetStageField(USoundControlBusMix& Mix, int32 StageIndex, EStageField Field, float Value)
	{
		FStageFieldGesture Gesture(Mix, StageIndex, Field);
		return Gesture.Commit(Value);
	}

	FStageFieldGesture::FStageFieldGesture(USoundControlBusMix& InMix, int32 InStageIndex, EStageField InField)
		: Mix(&InMix)
		, StageIndex(InStageIndex)
		, Field(InField)
	{
	}

	FStageFieldGesture::~FStageFieldGesture()
	{
		using namespace ControlBusMixCardModelPrivate;

		// A drag cut short still commits what it wrote.
		USoundControlBusMix* ResolvedMix = Mix.Get();
		if (Transaction && ResolvedMix)
		{
			NotifyMixChanged(*ResolvedMix, FindStageFieldProperty(Field), EPropertyChangeType::ValueSet);
		}
	}

	void FStageFieldGesture::Update(float Value)
	{
		Write(Value, true);
	}

	bool FStageFieldGesture::Commit(float Value)
	{
		const bool bWrote = Write(Value, false);
		Transaction.Reset();
		return bWrote;
	}

	bool FStageFieldGesture::Write(float Value, bool bIsInteractive)
	{
		using namespace ControlBusMixCardModelPrivate;

		USoundControlBusMix* ResolvedMix = Mix.Get();
		if (!ResolvedMix || !ResolvedMix->MixStages.IsValidIndex(StageIndex))
		{
			return false;
		}

		const USoundControlBus* Bus = ResolvedMix->MixStages[StageIndex].Bus;
		const float Stored = ReadStageField(*ResolvedMix, StageIndex, Field);
		const bool bChanged = !IsWithinPrecision(Bus, Field, Value, Stored);
		if (!bChanged && !Transaction)
		{
			return false;
		}

		if (!Transaction)
		{
			if (!IsMixWritable(*ResolvedMix))
			{
				return false;
			}

			Transaction = MakeUnique<FScopedTransaction>(GetFieldTransactionText(Field));
			ResolvedMix->Modify();
		}

		if (bChanged)
		{
			StoreStageField(ResolvedMix->MixStages[StageIndex], Field, Value);
		}

		NotifyMixChanged(*ResolvedMix, FindStageFieldProperty(Field), bIsInteractive ? EPropertyChangeType::Interactive : EPropertyChangeType::ValueSet);
		return true;
	}
} // namespace UE::Subsonic::Editor::ControlBusMixCardModel

namespace UE::Subsonic::Editor
{
	namespace ControlBusMixActionEventViewCustomizationPrivate
	{
		const FSubsonicEventAction_ControlBusMixBase* FindMixAction(const FActionEventViewContext& Context)
		{
			if (const FSubsonicEventAction_ControlBusMixActivate* Activate = Context.FindAction<FSubsonicEventAction_ControlBusMixActivate>())
			{
				return Activate;
			}

			return Context.FindAction<FSubsonicEventAction_ControlBusMixDeactivate>();
		}

		FSubsonicEventAction_ControlBusMixBase* GetMutableMixAction(FScopedActionEdit& Edit)
		{
			if (FSubsonicEventAction_ControlBusMixActivate* Activate = Edit.GetMutableAction<FSubsonicEventAction_ControlBusMixActivate>())
			{
				return Activate;
			}

			return Edit.GetMutableAction<FSubsonicEventAction_ControlBusMixDeactivate>();
		}

		USoundControlBusMix* FindMix(const FActionEventViewContext& Context)
		{
			const FSubsonicEventAction_ControlBusMixBase* Action = FindMixAction(Context);
			return Action ? Action->GetMix() : nullptr;
		}

		bool IsInstancedSource(const FActionEventViewContext& Context)
		{
			const FSubsonicEventAction_ControlBusMixBase* Action = FindMixAction(Context);
			return Action && Action->IsInstanced();
		}

		// The action's asset, or null for an instanced source.
		USoundControlBusMix* FindAssetMix(const FActionEventViewContext& Context)
		{
			return IsInstancedSource(Context) ? nullptr : FindMix(Context);
		}

		FName FindInstancedMixName(const FActionEventViewContext& Context)
		{
			const FSubsonicEventAction_ControlBusMixBase* Action = FindMixAction(Context);
			return Action ? Action->GetMixHandleName() : NAME_None;
		}

		// The first mix the drag carries, unloaded. Unset for any other operation or when it carries no mix.
		TOptional<FAssetData> FindDraggedMix(const FDragDropEvent& DragDropEvent)
		{
			const TSharedPtr<FAssetDragDropOp> AssetOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
			if (!AssetOperation.IsValid())
			{
				return { };
			}

			for (const FAssetData& Asset : AssetOperation->GetAssets())
			{
				if (ControlBusMixCardModel::IsMixAsset(Asset))
				{
					return Asset;
				}
			}

			return { };
		}

		// An instanced Deactivate Mix has no mix to take, and an instanced mix the mixer view can't edit takes no copy.
		bool CanDropMix(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context)
		{
			if (Context.bIsReadOnly || !FindDraggedMix(DragDropEvent).IsSet())
			{
				return false;
			}

			if (!IsInstancedSource(Context))
			{
				return true;
			}

			const bool bIsActivate = Context.FindAction<FSubsonicEventAction_ControlBusMixActivate>() != nullptr;
			return bIsActivate && ControlBusMixCardModel::IsMixerViewEditable(FindMix(Context), Context.bIsReadOnly);
		}

		// Sets the asset, or copies it into an instanced mix. False, writing nothing, when the drop can't take it.
		bool DropMix(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context)
		{
			if (!CanDropMix(DragDropEvent, Context))
			{
				return false;
			}

			const TOptional<FAssetData> DraggedMix = FindDraggedMix(DragDropEvent);
			USoundControlBusMix* Mix = Cast<USoundControlBusMix>(DraggedMix->GetAsset());
			if (!Mix)
			{
				return false;
			}

			if (IsInstancedSource(Context))
			{
				FControlBusMixActionEventViewCustomization::CopyInstancedMixFromAsset(Context, *Mix);
			}
			else
			{
				FControlBusMixActionEventViewCustomization::SetMix(Context, Mix);
			}
			return true;
		}

		bool IsMixActiveOnAuditionDevice(const FActionEventViewContext& Context)
		{
			if (!Context.OnGetAuditionDeviceId.IsBound())
			{
				return false;
			}

			const ::Audio::FDeviceId DeviceId = Context.OnGetAuditionDeviceId.Execute();
			if (IsInstancedSource(Context))
			{
				return ControlBusMixAction::IsInstancedMixActive(DeviceId, FindInstancedMixName(Context));
			}

			const USoundControlBusMix* Mix = FindMix(Context);
			return Mix && ControlBusMixCardModel::IsMixActiveOnDevice(*Mix, DeviceId);
		}

		TSharedRef<SWidget> MakeHint(const TAttribute<FText>& Hint)
		{
			return SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(Hint);
		}

		const FSlateBrush* GetSlidersBrush()
		{
			const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
			return SubsonicStyle ? SubsonicStyle->GetBrush("SubsonicEditor.Sliders") : FAppStyle::GetNoBrush();
		}

		void NotifyInstancedMixDiscarded()
		{
			FNotificationInfo Info(LOCTEXT("InstancedMixDiscardedNotification", "Instanced mix discarded. Undo to restore it."));
			Info.ExpireDuration = 4.0f;
			FSlateNotificationManager::Get().AddNotification(Info);
		}

		// Activate Mix card body: the mixer view, or a slot to pick a mix. An instanced mix also offers a copy from an asset.
		class SControlBusMixCard : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SControlBusMixCard) { }
				SLATE_ARGUMENT(FActionEventViewContext, Context)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				Context = InArgs._Context;

				USoundControlBusMix* Mix = FindMix(Context);
				if (!Mix)
				{
					ChildSlot
					[
						BuildEmptySlot()
					];
					return;
				}

				const USubsonicEventCollection* Collection = Context.Collection.Get();
				const FName CollectionPackage = Collection ? Collection->GetPackage()->GetFName() : NAME_None;
				const bool bIsRowReadOnly = Context.bIsReadOnly;

				TSharedRef<SWidget> MixerView = SNew(SSubsonicControlBusMixerView)
					.Mix(Mix)
					.ExcludedReferencer(CollectionPackage)
					.ReadOnlyReason_Lambda([bIsRowReadOnly, WeakMix = TWeakObjectPtr<USoundControlBusMix>(Mix)]()
					{
						return ControlBusMixCardModel::GetReadOnlyReason(WeakMix.Get(), bIsRowReadOnly);
					});

				const bool bIsEditableInstancedMix = IsInstancedSource(Context) && ControlBusMixCardModel::IsMixerViewEditable(Mix, bIsRowReadOnly);
				if (!bIsEditableInstancedMix)
				{
					ChildSlot
					[
						MixerView
					];
					return;
				}

				ChildSlot
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Left)
					.Padding(0.0f, 0.0f, 0.0f, 4.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(SSubsonicAssetSlot)
							.AllowedClass(USoundControlBusMix::StaticClass())
							.Hint(LOCTEXT("CopyFromAssetSlotHint", "copy from a mix asset"))
							.PickerToolTipText(LOCTEXT("CopyFromAssetTooltip", "Replace this mix's Duration, Retrigger and stages with a copy of a Control Bus Mix asset. Later edits to the asset don't change this mix."))
							.IsDropTarget(this, &SControlBusMixCard::IsAcceptingMixDrag)
							.OnAssetPicked(this, &SControlBusMixCard::OnMixPicked)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(8.0f, 0.0f, 0.0f, 0.0f)
						[
							SNew(SSubsonicAssetSlot)
							.Hint(LOCTEXT("CreateAssetSlotHint", "create a mix asset from current"))
							.Icon(FAppStyle::GetBrush("Icons.Plus"))
							.PickerToolTipText(LOCTEXT("CreateAssetTooltip", "Create a new Control Bus Mix asset from a copy of this mix. This action keeps its instanced mix, and the asset isn't linked to it."))
							.OnClicked(this, &SControlBusMixCard::OnCreateAssetClicked)
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						MixerView
					]
				];
			}

			virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
			{
				const bool bCanTakeMix = !FindMix(Context) || IsInstancedSource(Context);
				bIsAcceptingMixDrag = bCanTakeMix && CanDropMix(DragDropEvent, Context);
			}

			virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override
			{
				bIsAcceptingMixDrag = false;
			}

			virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
			{
				return bIsAcceptingMixDrag ? FReply::Handled() : FReply::Unhandled();
			}

			virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
			{
				const bool bWasAccepting = bIsAcceptingMixDrag;
				bIsAcceptingMixDrag = false;
				if (!bWasAccepting)
				{
					return FReply::Unhandled();
				}

				return DropMix(DragDropEvent, Context) ? FReply::Handled() : FReply::Unhandled();
			}

			virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
			{
				// The row would otherwise start an action drag from the body; the right button still reaches the row.
				return MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton ? FReply::Handled() : FReply::Unhandled();
			}

			virtual FReply OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
			{
				// Preview, because the faders and buttons consume the press before it would bubble here.
				if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
				{
					Context.OnRequestSelectRow.ExecuteIfBound();
				}

				return FReply::Unhandled();
			}

		private:
			TSharedRef<SWidget> BuildEmptySlot()
			{
				if (Context.bIsReadOnly || IsInstancedSource(Context))
				{
					return MakeHint(LOCTEXT("NoMixHint", "No mix"));
				}

				return SNew(SBox)
					.HAlign(HAlign_Left)
					[
						SNew(SSubsonicAssetSlot)
						.AllowedClass(USoundControlBusMix::StaticClass())
						.Hint(LOCTEXT("EmptyMixSlotHint", "drop a mix here"))
						.PickerToolTipText(LOCTEXT("PickMixTooltip", "Pick a Control Bus Mix, or drop one here."))
						.IsDropTarget(this, &SControlBusMixCard::IsAcceptingMixDrag)
						.OnAssetPicked(this, &SControlBusMixCard::OnMixPicked)
					];
			}

			bool IsAcceptingMixDrag() const
			{
				return bIsAcceptingMixDrag;
			}

			void OnCreateAssetClicked()
			{
				FControlBusMixActionEventViewCustomization::CreateAssetFromInstancedMix(Context);
			}

			void OnMixPicked(const FAssetData& Asset)
			{
				USoundControlBusMix* PickedMix = Cast<USoundControlBusMix>(Asset.GetAsset());
				if (!IsInstancedSource(Context))
				{
					FControlBusMixActionEventViewCustomization::SetMix(Context, PickedMix);
					return;
				}

				if (PickedMix)
				{
					FControlBusMixActionEventViewCustomization::CopyInstancedMixFromAsset(Context, *PickedMix);
				}
			}

			FActionEventViewContext Context;

			// Resolved on drag enter and cleared on leave or drop, so painting never resolves the action.
			bool bIsAcceptingMixDrag = false;
		};

		// The Mix row's asset picker, shown while the source is Asset.
		class SControlBusMixAssetButton : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SControlBusMixAssetButton) { }
				SLATE_ARGUMENT(FActionEventViewContext, Context)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				Context = InArgs._Context;

				ChildSlot
				[
					SAssignNew(Dropdown, SSubsonicSourceDropdown)
					.Icon(FSlateIconFinder::FindIconBrushForClass(USoundControlBusMix::StaticClass()))
					.Text(this, &SControlBusMixAssetButton::GetButtonText)
					.IsTextDim(this, &SControlBusMixAssetButton::IsButtonTextDim)
					.ButtonToolTipText(this, &SControlBusMixAssetButton::GetButtonToolTipText)
					.IsReadOnly(Context.bIsReadOnly)
					.OnGetRootPage(this, &SControlBusMixAssetButton::MakeAssetPage)
				];
			}

		private:
			FText GetButtonText() const
			{
				const USoundControlBusMix* Mix = FindAssetMix(Context);
				return Mix ? FText::FromName(Mix->GetFName()) : LOCTEXT("NoMixButtonText", "None");
			}

			bool IsButtonTextDim() const
			{
				return FindAssetMix(Context) == nullptr;
			}

			FText GetButtonToolTipText() const
			{
				if (Context.bIsReadOnly)
				{
					return LOCTEXT("MixSourceReadOnlyTooltip", "Inherited: edit the mix on the ancestor that authors this action.");
				}

				return LOCTEXT("MixAssetTooltip", "The Control Bus Mix asset, shared with everything else that activates it.");
			}

			TSharedRef<SWidget> MakeAssetPage()
			{
				FAssetPickerConfig PickerConfig;
				PickerConfig.Filter.ClassPaths.Add(USoundControlBusMix::StaticClass()->GetClassPathName());
				PickerConfig.OnAssetSelected = FOnAssetSelected::CreateSP(this, &SControlBusMixAssetButton::OnAssetPicked);
				PickerConfig.InitialAssetViewType = EAssetViewType::List;
				PickerConfig.SelectionMode = ESelectionMode::Single;
				PickerConfig.bAddFilterUI = false;
				PickerConfig.bAllowDragging = false;
				PickerConfig.bAllowNullSelection = false;
				PickerConfig.bFocusSearchBoxWhenOpened = true;
				PickerConfig.bShowBottomToolbar = false;

				USoundControlBusMix* Mix = FindAssetMix(Context);
				if (Mix)
				{
					PickerConfig.InitialAssetSelection = FAssetData(Mix);
				}

				return SSubsonicSourceDropdown::MakeAssetPicker(PickerConfig);
			}

			void OnAssetPicked(const FAssetData& Asset)
			{
				// A mix that fails to load is ignored rather than clearing the asset.
				USoundControlBusMix* Mix = Cast<USoundControlBusMix>(Asset.GetAsset());
				if (!Mix)
				{
					return;
				}

				FControlBusMixActionEventViewCustomization::SetMix(Context, Mix);
				Dropdown->CloseMenu();
			}

			FActionEventViewContext Context;
			TSharedPtr<SSubsonicSourceDropdown> Dropdown;
		};

		// The Mix row's source mode: Asset or Instanced.
		class SControlBusMixModeButton : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SControlBusMixModeButton)
				: _IsActivate(true)
			{ }
				SLATE_ARGUMENT(FActionEventViewContext, Context)
				SLATE_ARGUMENT(bool, IsActivate)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				Context = InArgs._Context;
				bIsActivate = InArgs._IsActivate;

				ChildSlot
				[
					SAssignNew(Dropdown, SSubsonicSourceDropdown)
					.Icon(this, &SControlBusMixModeButton::GetButtonIcon)
					.Text(this, &SControlBusMixModeButton::GetButtonText)
					.ButtonToolTipText(this, &SControlBusMixModeButton::GetButtonToolTipText)
					.IsReadOnly(Context.bIsReadOnly)
					.OnGetRootPage(this, &SControlBusMixModeButton::MakeModePage)
				];
			}

		private:
			const FSlateBrush* GetButtonIcon() const
			{
				if (IsInstancedSource(Context))
				{
					return GetSlidersBrush();
				}

				return FSlateIconFinder::FindIconBrushForClass(USoundControlBusMix::StaticClass());
			}

			FText GetButtonText() const
			{
				return IsInstancedSource(Context) ? LOCTEXT("InstanceButtonText", "Instance") : LOCTEXT("AssetButtonText", "Asset");
			}

			FText GetButtonToolTipText() const
			{
				if (Context.bIsReadOnly)
				{
					return LOCTEXT("MixSourceReadOnlyTooltip", "Inherited: edit the mix on the ancestor that authors this action.");
				}

				if (bIsActivate)
				{
					return LOCTEXT("ActivateMixSourceTooltip", "Where the mix comes from.\nAsset uses a Control Bus Mix asset, shared with everything else that activates it. Instance authors the mix on this action, with no link to any asset; each executor runs its own copy.");
				}

				return LOCTEXT("DeactivateMixSourceTooltip", "The mix to stop: a Control Bus Mix asset or this executor's instanced mix, by name.");
			}

			FText GetAssetSubtitle() const
			{
				if (IsInstancedSource(Context))
				{
					return LOCTEXT("AssetReplacesInstancedSubtitle", "Replaces the instanced mix");
				}

				return LOCTEXT("AssetSubtitle", "A Control Bus Mix asset, shared");
			}

			FText GetInstancedSubtitle() const
			{
				return bIsActivate ? LOCTEXT("InstancedActivateSubtitle", "Authored here, no asset link; one copy per executor") : LOCTEXT("InstancedDeactivateSubtitle", "An instanced mix in this collection, by name");
			}

			bool IsSourceChosen(bool bInstanced) const
			{
				return IsInstancedSource(Context) == bInstanced;
			}

			TSharedRef<SWidget> MakeModePage()
			{
				return SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SSubsonicSourceDropdown::MakeHeader(LOCTEXT("MixMenuHeader", "Mix"))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SSubsonicSourceDropdown::MakeEntry(
							LOCTEXT("AssetEntry", "Asset"),
							TAttribute<FText>::CreateSP(this, &SControlBusMixModeButton::GetAssetSubtitle),
							false,
							TAttribute<bool>::CreateSP(this, &SControlBusMixModeButton::IsSourceChosen, false),
							FSimpleDelegate::CreateSP(this, &SControlBusMixModeButton::OnModeChosen, false),
							LOCTEXT("AssetEntryTooltip", "Use a Control Bus Mix asset, shared with everything else that activates it."))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SSubsonicSourceDropdown::MakeEntry(
							LOCTEXT("InstanceEntry", "Instance"),
							TAttribute<FText>::CreateSP(this, &SControlBusMixModeButton::GetInstancedSubtitle),
							false,
							TAttribute<bool>::CreateSP(this, &SControlBusMixModeButton::IsSourceChosen, true),
							FSimpleDelegate::CreateSP(this, &SControlBusMixModeButton::OnModeChosen, true),
							bIsActivate
								? LOCTEXT("InstancedActivateEntryTooltip", "Author the mix on this action, saved in this collection and not linked to any asset. Each executor runs its own copy, which ends at its Duration, at a Deactivate Mix of this name, or when the executor ends.")
								: LOCTEXT("InstancedDeactivateEntryTooltip", "Stop this executor's copy of an instanced mix, by its name."))
					];
			}

			void OnModeChosen(bool bInstanced)
			{
				FControlBusMixActionEventViewCustomization::SetInstanced(Context, bInstanced);
				Dropdown->CloseMenu();
			}

			FActionEventViewContext Context;
			bool bIsActivate = true;
			TSharedPtr<SSubsonicSourceDropdown> Dropdown;
		};
	} // namespace ControlBusMixActionEventViewCustomizationPrivate

	TSharedRef<ISubsonicActionEventViewCustomization> FControlBusMixActionEventViewCustomization::MakeActivateInstance()
	{
		return MakeShared<FControlBusMixActionEventViewCustomization>(true);
	}

	TSharedRef<ISubsonicActionEventViewCustomization> FControlBusMixActionEventViewCustomization::MakeDeactivateInstance()
	{
		return MakeShared<FControlBusMixActionEventViewCustomization>(false);
	}

	FControlBusMixActionEventViewCustomization::FControlBusMixActionEventViewCustomization(bool bInIsActivate)
		: bIsActivate(bInIsActivate)
	{
	}

	void FControlBusMixActionEventViewCustomization::SetMix(const FActionEventViewContext& Context, USoundControlBusMix* Mix)
	{
		using namespace ControlBusMixActionEventViewCustomizationPrivate;

		const FSubsonicEventAction_ControlBusMixBase* Current = FindMixAction(Context);
		if (!Current)
		{
			return;
		}

		const bool bWasInstanced = Current->IsInstanced();
		if (!bWasInstanced && Current->GetMix() == Mix)
		{
			return;
		}

		const USoundControlBusMix* PreviousMix = Current->GetMix();
		const bool bDiscardsInstancedStages = bWasInstanced && PreviousMix && !PreviousMix->MixStages.IsEmpty();

		FScopedActionEdit Edit(Context, LOCTEXT("SetMix", "Set Mix"), EActionEventViewMutation::Structural);
		FSubsonicEventAction_ControlBusMixBase* Action = GetMutableMixAction(Edit);
		if (!Action)
		{
			return;
		}

		if (bWasInstanced)
		{
			Action->MixSource.InitializeAsScriptStruct(FControlBusMixSource_Asset::StaticStruct());
		}

		FControlBusMixSource_Asset* AssetSource = Action->MixSource.GetMutablePtr<FControlBusMixSource_Asset>();
		if (AssetSource)
		{
			AssetSource->Mix = Mix;
		}

		if (bDiscardsInstancedStages)
		{
			NotifyInstancedMixDiscarded();
		}
	}

	void FControlBusMixActionEventViewCustomization::SetInstanced(const FActionEventViewContext& Context, bool bInstanced)
	{
		using namespace ControlBusMixActionEventViewCustomizationPrivate;

		const FSubsonicEventAction_ControlBusMixBase* Current = FindMixAction(Context);
		if (!Current || Current->IsInstanced() == bInstanced)
		{
			return;
		}

		const USoundControlBusMix* PreviousMix = Current->GetMix();
		const bool bDiscardsInstancedStages = !bInstanced && PreviousMix && !PreviousMix->MixStages.IsEmpty();

		{
			const FText Description = bInstanced ? LOCTEXT("UseMixInstance", "Use Mix Instance") : LOCTEXT("UseMixAsset", "Use Mix Asset");
			FScopedActionEdit Edit(Context, Description, EActionEventViewMutation::Structural);
			FSubsonicEventAction_ControlBusMixBase* Action = GetMutableMixAction(Edit);
			USubsonicEventCollection* Collection = Context.Collection.Get();
			if (!Action || !Collection)
			{
				return;
			}

			const UScriptStruct* ActionStruct = Edit.GetMutableAction<FSubsonicEventAction_ControlBusMixActivate>()
				? FSubsonicEventAction_ControlBusMixActivate::StaticStruct()
				: FSubsonicEventAction_ControlBusMixDeactivate::StaticStruct();
			ControlBusMixCardModel::SetMixInstanced(*Collection, *Action, *ActionStruct, bInstanced);
		}

		if (bDiscardsInstancedStages)
		{
			NotifyInstancedMixDiscarded();
		}

		const FSubsonicEventAction_ControlBusMixBase* Switched = FindMixAction(Context);
		if (bInstanced && Switched && Switched->GetMixHandleName().IsNone())
		{
			Context.OnRequestName.ExecuteIfBound();
		}
	}

	void FControlBusMixActionEventViewCustomization::CopyInstancedMixFromAsset(const FActionEventViewContext& Context, const USoundControlBusMix& Asset)
	{
		using namespace ControlBusMixActionEventViewCustomizationPrivate;

		if (Context.bIsReadOnly || !IsInstancedSource(Context))
		{
			return;
		}

		USoundControlBusMix* InstancedMix = FindMix(Context);
		if (!InstancedMix || !ControlBusMixCardModel::CopyFromAsset(*InstancedMix, Asset))
		{
			return;
		}

		FNotificationInfo Info(FText::Format(LOCTEXT("CopiedFromAssetNotification", "Copied mix settings from {0}"), FText::FromString(Asset.GetName())));
		Info.ExpireDuration = 2.0f;
		FSlateNotificationManager::Get().AddNotification(Info);
	}

	void FControlBusMixActionEventViewCustomization::CreateAssetFromInstancedMix(const FActionEventViewContext& Context)
	{
		using namespace ControlBusMixActionEventViewCustomizationPrivate;

		const USoundControlBusMix* InstancedMix = IsInstancedSource(Context) ? FindMix(Context) : nullptr;
		const USubsonicEventCollection* Collection = Context.Collection.Get();
		if (!InstancedMix || !Collection)
		{
			return;
		}

		FSaveAssetDialogConfig DialogConfig;
		DialogConfig.DialogTitleOverride = LOCTEXT("CreateMixAssetDialogTitle", "Create Mix Asset");
		DialogConfig.DefaultPath = FPackageName::GetLongPackagePath(Collection->GetPackage()->GetName());
		DialogConfig.DefaultAssetName = FString::Printf(TEXT("CBM_%s"), *FindInstancedMixName(Context).ToString());
		DialogConfig.AssetClassNames.Add(USoundControlBusMix::StaticClass()->GetClassPathName());
		DialogConfig.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::Disallow;

		IContentBrowserSingleton& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();
		const FString ObjectPath = ContentBrowser.CreateModalSaveAssetDialog(DialogConfig);
		if (ObjectPath.IsEmpty())
		{
			return;
		}

		const FString PackageName = FPackageName::ObjectPathToPackageName(ObjectPath);
		USoundControlBusMix* NewMix = ControlBusMixCardModel::CreateMixAsset(*InstancedMix, PackageName);
		if (!NewMix)
		{
			return;
		}

		ContentBrowser.SyncBrowserToAssets({ FAssetData(NewMix) });

		FNotificationInfo Info(FText::Format(LOCTEXT("CreatedAssetNotification", "Created {0}"), FText::FromString(NewMix->GetName())));
		Info.ExpireDuration = 3.0f;
		FSlateNotificationManager::Get().AddNotification(Info);
	}

	FReply FControlBusMixActionEventViewCustomization::AcceptRowDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context)
	{
		const bool bDropped = ControlBusMixActionEventViewCustomizationPrivate::DropMix(DragDropEvent, Context);
		return bDropped ? FReply::Handled() : FReply::Unhandled();
	}

	TSharedRef<SWidget> FControlBusMixActionEventViewCustomization::BuildBody(const FActionEventViewContext& Context)
	{
		if (!bIsActivate)
		{
			return SNullWidget::NullWidget;
		}

		return SNew(ControlBusMixActionEventViewCustomizationPrivate::SControlBusMixCard)
			.Context(Context);
	}

	TSharedRef<SWidget> FControlBusMixActionEventViewCustomization::BuildCollapsedSummary(const FActionEventViewContext& Context)
	{
		using namespace ControlBusMixActionEventViewCustomizationPrivate;

		return MakeHint(TAttribute<FText>::CreateLambda([Context]()
		{
			const USoundControlBusMix* Mix = FindMix(Context);
			return Mix ? ControlBusMixCardModel::GetCollapsedSummary(*Mix) : FText::GetEmpty();
		}));
	}

	TSharedRef<SWidget> FControlBusMixActionEventViewCustomization::BuildRowPrefix(const FActionEventViewContext& Context)
	{
		return SNew(ControlBusMixActionEventViewCustomizationPrivate::SControlBusMixModeButton)
			.Context(Context)
			.IsActivate(bIsActivate);
	}

	TSharedRef<SWidget> FControlBusMixActionEventViewCustomization::BuildRowExtension(const FActionEventViewContext& Context)
	{
		using namespace ControlBusMixActionEventViewCustomizationPrivate;

		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility_Lambda([Context]()
				{
					return IsInstancedSource(Context) ? EVisibility::Collapsed : EVisibility::Visible;
				})
				[
					SNew(SControlBusMixAssetButton)
					.Context(Context)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SBox)
				.Visibility_Lambda([Context]()
				{
					bool bHasTarget = FindMix(Context) != nullptr;
					if (IsInstancedSource(Context))
					{
						bHasTarget = !FindInstancedMixName(Context).IsNone();
					}

					const bool bShowHint = !bHasTarget && !Context.bIsReadOnly;
					return bShowHint ? EVisibility::Visible : EVisibility::Collapsed;
				})
				[
					MakeHint(TAttribute<FText>::CreateLambda([Context, bIsActivate = bIsActivate]()
					{
						if (IsInstancedSource(Context))
						{
							return bIsActivate ? LOCTEXT("NameInstancedMixHint", "Name the mix") : LOCTEXT("PickInstancedMixToDeactivateHint", "Pick the mix to deactivate");
						}

						return bIsActivate ? LOCTEXT("PickMixToActivateHint", "Pick the mix to activate") : LOCTEXT("PickMixToDeactivateHint", "Pick the mix to deactivate");
					}))
				]
			];

		if (!bIsActivate)
		{
			return Row;
		}

		Row->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.ToolTipText_Lambda([Context]()
				{
					if (IsInstancedSource(Context))
					{
						return LOCTEXT("InstancedLifetimeTooltip", "Set by the mix's Duration. The mix also ends when the executor running this collection ends.");
					}

					return LOCTEXT("LifetimeTooltip", "Set by the mix's Duration.");
				})
				.Text_Lambda([Context]()
				{
					const USoundControlBusMix* Mix = FindMix(Context);
					if (!Mix)
					{
						return FText::GetEmpty();
					}

					return ControlBusMixCardModel::GetLifetimeLabel(*Mix);
				})
			];

		Row->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([Context]()
				{
					return IsMixActiveOnAuditionDevice(Context) ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.ToolTipText_Lambda([Context]()
				{
					return IsInstancedSource(Context)
						? LOCTEXT("InstancedActiveTooltip", "Active on the audition device.")
						: LOCTEXT("ActiveTooltip", "Active on the audition device. Timed mixes stay marked until stopped.");
				})
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.FilledCircle"))
					.ColorAndOpacity(FAppStyle::GetSlateColor("Colors.AccentGreen"))
					.DesiredSizeOverride(FVector2D(8.0f, 8.0f))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.Text(LOCTEXT("Active", "Active"))
				]
			];

		return Row;
	}

	TOptional<EItemDropZone> FControlBusMixActionEventViewCustomization::CanAcceptRowDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context) const
	{
		if (!ControlBusMixActionEventViewCustomizationPrivate::CanDropMix(DragDropEvent, Context))
		{
			return { };
		}

		return EItemDropZone::OntoItem;
	}

	bool FControlBusMixActionEventViewCustomization::HasBody(const FActionEventViewContext& Context) const
	{
		return bIsActivate;
	}

	bool FControlBusMixActionEventViewCustomization::ShowsDisplayInfo(const FActionEventViewContext& Context) const
	{
		return false;
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
