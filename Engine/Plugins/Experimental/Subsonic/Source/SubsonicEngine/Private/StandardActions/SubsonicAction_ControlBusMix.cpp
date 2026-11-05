// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/SubsonicAction_ControlBusMix.h"

#include "Algo/AnyOf.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioModulation.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Internationalization/Internationalization.h"
#include "SoundControlBusMix.h"
#include "StandardEventSubscribers/SubsonicControlBusMixSubscriber.h"
#include "SubsonicCoreLog.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicExecutor.h"
#include "SubsonicValidation.h"
#include "UObject/UObjectGlobals.h"

#if WITH_EDITOR
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "SubsonicActions"


namespace UE::Subsonic
{
	namespace ControlBusMixActionPrivate
	{
		AudioModulation::FAudioModulationManager* FindExecutorModulationManager(const Core::FExecutorScopeKey& ScopeKey, const USoundControlBusMix& InMix)
		{
			AudioModulation::FAudioModulationManager* Manager = ControlBusMixAction::FindModulationManager(ScopeKey.DeviceId);
			if (!Manager)
			{
				// Set only when the line prints, so turning on Verbose later still shows it.
				static bool bLoggedNoModulation = false;
				if (!bLoggedNoModulation && UE_LOG_ACTIVE(LogSubsonic, Verbose))
				{
					bLoggedNoModulation = true;
					UE_LOGF(LogSubsonic, Verbose, "Mix action skipped '%ls': audio device %u is gone or has no modulation plugin enabled. Logged once.", *InMix.GetName(), ScopeKey.DeviceId);
				}
			}
			return Manager;
		}

#if WITH_EDITOR
		// The faders icon the audio component modifier actions use.
		const FSlateBrush* GetMixIcon()
		{
			const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
			if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
			{
				return SubsonicStyle->GetBrush("SubsonicEditor.Sliders");
			}

			return nullptr;
		}

		// False, with an Error, when no mix is assigned.
		bool ValidateHasMix(const USoundControlBusMix* InMix, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext)
		{
			using namespace Core::Validation;

			if (!InMix)
			{
				OutValidationContext.Add(FSubsonicDataValidationContext
				{
					.Severity = ESeverity::Error,
					.Message = LOCTEXT("ControlBusMix_NoMix", "No 'Mix' assigned; this action does nothing."),
					.ProducerId = "ActionConfig"
				});
				return false;
			}

			return true;
		}

		// False, with an Error, when an instanced source has no name.
		bool ValidateHasName(FName Name, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext)
		{
			using namespace Core::Validation;

			if (Name.IsNone())
			{
				OutValidationContext.Add(FSubsonicDataValidationContext
				{
					.Severity = ESeverity::Error,
					.Message = LOCTEXT("ControlBusMix_NoName", "No 'Name' set for the instanced mix; this action does nothing."),
					.ProducerId = "ActionConfig"
				});
				return false;
			}

			return true;
		}

		// Warnings for mix settings an activation cannot use.
		void ValidateMixToActivate(const USoundControlBusMix& InMix, const FText& MixName, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext)
		{
			using namespace Core::Validation;

			const auto AddWarning = [&MixName, &OutValidationContext](const FText& Pattern)
			{
				OutValidationContext.Add(FSubsonicDataValidationContext
				{
					.Severity = ESeverity::Warning,
					.Message = FText::Format(Pattern, MixName),
					.ProducerId = "ActionConfig"
				});
			};

			if (InMix.MixStages.IsEmpty())
			{
				AddWarning(LOCTEXT("ControlBusMix_NoStages", "Mix '{0}' has no stages, so it changes nothing."));
			}

			const bool bHasNullBus = Algo::AnyOf(InMix.MixStages, [](const FSoundControlBusMixStage& Stage)
			{
				return Stage.Bus == nullptr;
			});
			if (bHasNullBus)
			{
				AddWarning(LOCTEXT("ControlBusMix_NullBus", "Mix '{0}' has a stage with no Bus; that stage does nothing."));
			}

			TSet<const USoundControlBus*> StageBuses;
			bool bHasDuplicateBus = false;
			for (const FSoundControlBusMixStage& Stage : InMix.MixStages)
			{
				if (!Stage.Bus)
				{
					continue;
				}

				bool bIsAlreadyInSet = false;
				StageBuses.Add(Stage.Bus, &bIsAlreadyInSet);
				bHasDuplicateBus |= bIsAlreadyInSet;
			}
			if (bHasDuplicateBus)
			{
				AddWarning(LOCTEXT("ControlBusMix_DuplicateBus", "Mix '{0}' has two stages on one Bus; only one of them applies."));
			}
		}

		void AddInstancedMixNameFinding(Core::Validation::ESeverity Severity, const FText& Message, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext)
		{
			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
			{
				.Severity = Severity,
				.Message = Message,
				.ProducerId = ControlBusMixAction::InstancedMixNamesProducerId
			});
		}

		// Whether OwningEvent, one of Definition's own events, overrides an event of an ancestor collection.
		bool IsOverridingEvent(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& OwningEvent)
		{
			FName EventName;
			for (const TPair<FName, Core::FSubsonicEvent>& EventPair : Definition.GetEvents())
			{
				if (&EventPair.Value == &OwningEvent)
				{
					EventName = EventPair.Key;
					break;
				}
			}

			if (EventName.IsNone())
			{
				return false;
			}

			bool bIsOverriding = false;
			Definition.IterateReferencedCollections([EventName, &bIsOverriding](const Core::FSubsonicEventCollectionDefinition& Ancestor)
			{
				Ancestor.ForEachEffectiveEvent([EventName, &bIsOverriding](FName AncestorEventName, const Core::FSubsonicEvent&, bool, const Core::FEventCollectionAncestorMetadata&)
				{
					bIsOverriding |= AncestorEventName == EventName;
				});
			});
			return bIsOverriding;
		}

		// The names of the inherited instanced Deactivate Mix actions that no Activate Mix in the effective collection has, sorted.
		TArray<FName> GetUnmatchedInheritedDeactivateNames(const Core::FSubsonicEventCollectionDefinition& Definition)
		{
			const TArray<FName> ActivateNames = ControlBusMixAction::GetInstancedMixNames(Definition);
			TArray<FName> Names;
			Definition.ForEachEffectiveEvent([&ActivateNames, &Names](FName, const Core::FSubsonicEvent& Event, bool bIsInherited, const Core::FEventCollectionAncestorMetadata&)
			{
				if (!bIsInherited)
				{
					return;
				}

				for (const Core::FSubsonicEventActionDefinition& ActionDefinition : Event.GetActionCollection())
				{
					const FSubsonicEventAction_ControlBusMixDeactivate* Deactivate = ActionDefinition.GetAction().GetPtr<FSubsonicEventAction_ControlBusMixDeactivate>();
					const bool bIsNamedInstanced = Deactivate && Deactivate->IsInstanced() && !Deactivate->Name.IsNone();
					if (bIsNamedInstanced && !ActivateNames.Contains(Deactivate->Name))
					{
						Names.AddUnique(Deactivate->Name);
					}
				}
			});
			Names.Sort(FNameLexicalLess());
			return Names;
		}

		USoundControlBusMix* NewInstancedMix(UObject& Outer)
		{
			return NewObject<USoundControlBusMix>(&Outer, NAME_None, RF_Transactional);
		}

		// BaseName, or BaseName with a number suffix that no other instanced Activate Mix in the collection uses.
		FName MakeInstancedMixNameUnique(const Core::FSubsonicEventCollectionDefinition& Definition, const FSubsonicEventAction_ControlBusMixActivate& Action, FName BaseName)
		{
			const TArray<FName> OtherNames = ControlBusMixAction::GetInstancedMixNames(Definition, &Action);
			return ControlBusMixAction::MakeUniqueInstancedMixName(BaseName, OtherNames);
		}

#endif // WITH_EDITOR
	} // namespace ControlBusMixActionPrivate

	USoundControlBusMix* FSubsonicEventAction_ControlBusMixBase::GetMix() const
	{
		if (const FControlBusMixSource_Asset* AssetSource = MixSource.GetPtr<FControlBusMixSource_Asset>())
		{
			return AssetSource->Mix;
		}

		if (const FControlBusMixSource_Instanced* InstancedSource = MixSource.GetPtr<FControlBusMixSource_Instanced>())
		{
			return InstancedSource->Mix;
		}

		return nullptr;
	}

	bool FSubsonicEventAction_ControlBusMixBase::IsInstanced() const
	{
		return MixSource.GetPtr<FControlBusMixSource_Instanced>() != nullptr;
	}

#if WITH_EDITOR
	bool FSubsonicEventAction_ControlBusMixBase::IsPropertyVisible(FName PropertyName) const
	{
		if (PropertyName == GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ControlBusMixBase, Name))
		{
			return IsInstanced();
		}

		return Super::IsPropertyVisible(PropertyName);
	}

	void FSubsonicEventAction_ControlBusMixBase::InitializeDefaultName(const UScriptStruct* /*ActionStruct*/, FName /*BaseName*/)
	{
	}
#endif // WITH_EDITOR

	namespace ControlBusMixAction
	{
		AudioModulation::FAudioModulationManager* FindModulationManager(::Audio::FDeviceId DeviceId)
		{
			const FAudioDevice* AudioDevice = FindAudioDevice(DeviceId);
			if (!AudioDevice || !AudioDevice->IsModulationPluginEnabled())
			{
				return nullptr;
			}

			return static_cast<AudioModulation::FAudioModulationManager*>(AudioDevice->ModulationInterface.Get());
		}

		void CopyMixSettings(const USoundControlBusMix& Source, USoundControlBusMix& Target)
		{
			Target.Duration = Source.Duration;
			Target.bRetriggerOnActivation = Source.bRetriggerOnActivation;
			Target.MixStages = Source.MixStages;
		}
	} // namespace ControlBusMixAction

	void FSubsonicEventAction_ControlBusMixActivate::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace ControlBusMixActionPrivate;

		USoundControlBusMix* Mix = GetMix();
		if (!Mix)
		{
			UE_LOGF(LogSubsonic, Verbose, "Activate Mix skipped: no Mix assigned.");
			return;
		}

		const bool bIsInstanced = IsInstanced();
		if (bIsInstanced && Name.IsNone())
		{
			UE_LOGF(LogSubsonic, Verbose, "Activate Mix skipped: the instanced mix has no Name.");
			return;
		}

		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		if (bIsInstanced)
		{
			USubsonicControlBusMixSubscriber* Subscriber = FindDeviceSubsystem<USubsonicControlBusMixSubscriber>(ScopeKey);
			if (!Subscriber)
			{
				UE_LOGF(LogSubsonic, Verbose, "Activate Mix skipped instanced mix '%ls': audio device %u is gone.", *Name.ToString(), ScopeKey.DeviceId);
				return;
			}

			Subscriber->ActivateMix(ScopeKey, Name, *Mix);
			return;
		}

		AudioModulation::FAudioModulationManager* Manager = FindExecutorModulationManager(ScopeKey, *Mix);
		if (!Manager)
		{
			return;
		}

		UE_LOGF(LogSubsonic, VeryVerbose, "Activate Mix '%ls' on audio device %u.", *Mix->GetName(), ScopeKey.DeviceId);
		Manager->ActivateBusMix(*Mix);
	}

	void FSubsonicEventAction_ControlBusMixDeactivate::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace ControlBusMixActionPrivate;

		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		if (IsInstanced())
		{
			if (Name.IsNone())
			{
				UE_LOGF(LogSubsonic, Verbose, "Deactivate Mix skipped: the instanced mix has no Name.");
				return;
			}

			USubsonicControlBusMixSubscriber* Subscriber = FindDeviceSubsystem<USubsonicControlBusMixSubscriber>(ScopeKey);
			if (!Subscriber)
			{
				UE_LOGF(LogSubsonic, Verbose, "Deactivate Mix skipped instanced mix '%ls': audio device %u is gone.", *Name.ToString(), ScopeKey.DeviceId);
				return;
			}

			const bool bDeactivated = Subscriber->DeactivateMix(ScopeKey, Name);
			UE_CLOGF(!bDeactivated, LogSubsonic, VeryVerbose, "Deactivate Mix: instanced mix '%ls' is not active for %ls.", *Name.ToString(), *ScopeKey.ToString());
			return;
		}

		USoundControlBusMix* Mix = GetMix();
		if (!Mix)
		{
			UE_LOGF(LogSubsonic, Verbose, "Deactivate Mix skipped: no Mix assigned.");
			return;
		}

		AudioModulation::FAudioModulationManager* Manager = FindExecutorModulationManager(ScopeKey, *Mix);
		if (!Manager)
		{
			return;
		}

		UE_LOGF(LogSubsonic, VeryVerbose, "Deactivate Mix '%ls' on audio device %u.", *Mix->GetName(), ScopeKey.DeviceId);
		Manager->DeactivateBusMix(*Mix);
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_ControlBusMixActivate::GetDisplayInfo() const
	{
		const USoundControlBusMix* Mix = GetMix();
		if (!Mix)
		{
			return Super::GetDisplayInfo();
		}

		const FText Lifetime = ControlBusMixAction::GetLifetimeText(*Mix);
		if (IsInstanced())
		{
			if (Name.IsNone())
			{
				return Super::GetDisplayInfo();
			}

			return FText::Format(LOCTEXT("ActivateInstancedMix_DisplayInfoFormat", "{0} (instanced, {1})"), FText::FromName(Name), Lifetime);
		}

		return FText::Format(LOCTEXT("ActivateMix_DisplayInfoFormat", "{0} ({1})"), FText::FromString(Mix->GetName()), Lifetime);
	}

	const FSlateBrush* FSubsonicEventAction_ControlBusMixActivate::GetEditorIcon() const
	{
		const FSlateBrush* Icon = ControlBusMixActionPrivate::GetMixIcon();
		return Icon ? Icon : Super::GetEditorIcon();
	}

	void FSubsonicEventAction_ControlBusMixActivate::IsDataValid(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& OwningEvent, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		using namespace ControlBusMixActionPrivate;
		using namespace Core::Validation;

		// E.g. this override renamed the parent's Activate Mix or made it an asset; the inherited Deactivate rows can't show
		// it, so this row does.
		if (IsOverridingEvent(Definition, OwningEvent))
		{
			for (const FName UnmatchedName : GetUnmatchedInheritedDeactivateNames(Definition))
			{
				AddInstancedMixNameFinding(ESeverity::Warning, FText::Format(LOCTEXT("ControlBusMix_UnknownInheritedInstancedMixName", "An inherited Deactivate Mix names instanced mix '{0}', which no Activate Mix in this collection has, so it does nothing."), FText::FromName(UnmatchedName)), OutValidationContext);
			}
		}

		const USoundControlBusMix* Mix = GetMix();
		if (!IsInstanced())
		{
			if (ValidateHasMix(Mix, OutValidationContext))
			{
				ValidateMixToActivate(*Mix, FText::FromString(Mix->GetName()), OutValidationContext);
			}
			return;
		}

		const bool bHasName = ValidateHasName(Name, OutValidationContext);
		const bool bHasMix = ValidateHasMix(Mix, OutValidationContext);
		if (bHasName && bHasMix)
		{
			ValidateMixToActivate(*Mix, FText::FromName(Name), OutValidationContext);
		}

		const TArray<FName> OtherNames = ControlBusMixAction::GetInstancedMixNames(Definition, this);
		if (bHasName && OtherNames.Contains(Name))
		{
			AddInstancedMixNameFinding(ESeverity::Error, FText::Format(LOCTEXT("ControlBusMix_DuplicateInstancedMixName", "Another Activate Mix in this collection also names its instanced mix '{0}'. Rename one of them."), FText::FromName(Name)), OutValidationContext);
		}
	}

	bool FSubsonicEventAction_ControlBusMixActivate::OnPostEditChange(const Core::FActionHandle& /*InHandle*/, bool /*bInIsInteractive*/, UObject* InOuter)
	{
		const bool bNeedsMix = IsInstanced() && !GetMix();
		USubsonicEventCollection* Collection = Cast<USubsonicEventCollection>(InOuter);
		if (!bNeedsMix || !Collection)
		{
			return false;
		}

		EnsureInstancedMix(*Collection, nullptr);
		return true;
	}

	void FSubsonicEventAction_ControlBusMixActivate::OnPostDuplicate(TConstArrayView<Core::FSubsonicEventActionDefinition*> InCopiedActions, UObject* InOuter)
	{
		using namespace ControlBusMixActionPrivate;

		FControlBusMixSource_Instanced* InstancedSource = MixSource.GetMutablePtr<FControlBusMixSource_Instanced>();
		if (!InstancedSource)
		{
			return;
		}

		USubsonicEventCollection* Collection = Cast<USubsonicEventCollection>(InOuter);
		if (!Collection)
		{
			return;
		}

		const USoundControlBusMix* SourceMix = InstancedSource->Mix;
		if (SourceMix)
		{
			// Asset flags stay behind; RF_Transactional comes from the source at construction, so undo removes the copy.
			const EObjectFlags CopiedFlags = RF_AllFlags & ~(RF_Public | RF_Standalone);
			UObject* CopiedObject = StaticDuplicateObject(SourceMix, Collection, NAME_None, CopiedFlags);
			InstancedSource->Mix = CastChecked<USoundControlBusMix>(CopiedObject);
		}
		else
		{
			// A paste whose mix didn't resolve.
			UE_LOGF(LogSubsonic, Verbose, "Copied Activate Mix '%ls' had no instanced mix to copy; it starts empty.", *Name.ToString());
			InstancedSource->Mix = NewInstancedMix(*Collection);
		}

		const FName OldName = Name;
		const FName BaseName = OldName.IsNone() ? ControlBusMixAction::DefaultInstancedMixName : OldName;
		Name = MakeInstancedMixNameUnique(Collection->GetDefinition(), *this, BaseName);
		if (Name == OldName || OldName.IsNone())
		{
			return;
		}

		UE_LOGF(LogSubsonic, Verbose, "Copied Activate Mix renamed its instanced mix '%ls' to '%ls'.", *OldName.ToString(), *Name.ToString());
		for (Core::FSubsonicEventActionDefinition* CopiedAction : InCopiedActions)
		{
			const FSubsonicEventAction_ControlBusMixDeactivate* Deactivate = CopiedAction->GetAction().GetPtr<FSubsonicEventAction_ControlBusMixDeactivate>();
			const bool bFollowsThisMix = Deactivate && Deactivate->IsInstanced() && Deactivate->Name == OldName;
			if (!bFollowsThisMix)
			{
				continue;
			}

			// The type was checked above; the definition has no typed mutable accessor.
			FSubsonicEventAction_ControlBusMixDeactivate* MutableDeactivate = static_cast<FSubsonicEventAction_ControlBusMixDeactivate*>(CopiedAction->GetMutableActionBase());
			MutableDeactivate->Name = Name;
		}
	}

	void FSubsonicEventAction_ControlBusMixActivate::EnsureInstancedMix(USubsonicEventCollection& InCollection, const USoundControlBusMix* InCopyFrom)
	{
		using namespace ControlBusMixActionPrivate;

		FControlBusMixSource_Instanced* InstancedSource = MixSource.GetMutablePtr<FControlBusMixSource_Instanced>();
		if (!InstancedSource || InstancedSource->Mix)
		{
			return;
		}

		USoundControlBusMix* NewMix = NewInstancedMix(InCollection);
		if (InCopyFrom)
		{
			ControlBusMixAction::CopyMixSettings(*InCopyFrom, *NewMix);
		}
		InstancedSource->Mix = NewMix;

		// An unnamed switch is left for the user to name.
		if (Name.IsNone())
		{
			return;
		}

		Name = MakeInstancedMixNameUnique(InCollection.GetDefinition(), *this, Name);
	}

	FText FSubsonicEventAction_ControlBusMixDeactivate::GetDisplayInfo() const
	{
		if (IsInstanced())
		{
			if (Name.IsNone())
			{
				return Super::GetDisplayInfo();
			}

			return FText::Format(LOCTEXT("DeactivateInstancedMix_DisplayInfoFormat", "{0} (instanced)"), FText::FromName(Name));
		}

		const USoundControlBusMix* Mix = GetMix();
		if (!Mix)
		{
			return Super::GetDisplayInfo();
		}

		return FText::FromString(Mix->GetName());
	}

	const FSlateBrush* FSubsonicEventAction_ControlBusMixDeactivate::GetEditorIcon() const
	{
		const FSlateBrush* Icon = ControlBusMixActionPrivate::GetMixIcon();
		return Icon ? Icon : Super::GetEditorIcon();
	}

	void FSubsonicEventAction_ControlBusMixDeactivate::IsDataValid(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		using namespace ControlBusMixActionPrivate;

		if (IsInstanced())
		{
			const bool bHasName = ValidateHasName(Name, OutValidationContext);
			const TArray<FName> ActivateNames = ControlBusMixAction::GetInstancedMixNames(Definition);
			if (bHasName && !ActivateNames.Contains(Name))
			{
				AddInstancedMixNameFinding(Core::Validation::ESeverity::Warning, FText::Format(LOCTEXT("ControlBusMix_UnknownInstancedMixName", "No Activate Mix in this collection has an instanced mix named '{0}', so this does nothing."), FText::FromName(Name)), OutValidationContext);
			}
			return;
		}

		ValidateHasMix(GetMix(), OutValidationContext);
	}

	namespace ControlBusMixAction
	{
		const FName InstancedMixNamesProducerId = "ControlBusMixInstancedMixNames";
		const FName DefaultInstancedMixName = "NewMix";

		TArray<FName> GetInstancedMixNames(const Core::FSubsonicEventCollectionDefinition& Definition, const FSubsonicEventAction_ControlBusMixActivate* Excluded)
		{
			TArray<FName> Names;
			Definition.ForEachEffectiveEvent([&Names, Excluded](FName, const Core::FSubsonicEvent& Event, bool, const Core::FEventCollectionAncestorMetadata&)
			{
				for (const Core::FSubsonicEventActionDefinition& ActionDefinition : Event.GetActionCollection())
				{
					const FSubsonicEventAction_ControlBusMixActivate* Activate = ActionDefinition.GetAction().GetPtr<FSubsonicEventAction_ControlBusMixActivate>();
					if (Activate && Activate != Excluded && Activate->IsInstanced() && !Activate->Name.IsNone())
					{
						Names.AddUnique(Activate->Name);
					}
				}
			});
			Names.Sort(FNameLexicalLess());
			return Names;
		}

		FName MakeUniqueInstancedMixName(FName BaseName, TConstArrayView<FName> TakenNames)
		{
			FName UniqueName = BaseName;
			for (int32 Suffix = 1; TakenNames.Contains(UniqueName); ++Suffix)
			{
				UniqueName = FName(BaseName, NAME_EXTERNAL_TO_INTERNAL(Suffix));
			}
			return UniqueName;
		}

		FText GetLifetimeText(const USoundControlBusMix& InMix)
		{
			if (InMix.Duration < 0.0)
			{
				return LOCTEXT("ControlBusMix_UntilDeactivated", "until deactivated");
			}

			FNumberFormattingOptions Options;
			Options.MaximumFractionalDigits = 2;
			return FText::Format(LOCTEXT("ControlBusMix_DurationFormat", "{0} s"), FText::AsNumber(InMix.Duration, &Options));
		}

		bool IsInstancedMixActive(::Audio::FDeviceId DeviceId, FName Name)
		{
			if (DeviceId == INDEX_NONE || Name.IsNone())
			{
				return false;
			}

			Core::FExecutorScopeKey DeviceKey;
			DeviceKey.DeviceId = DeviceId;
			const USubsonicControlBusMixSubscriber* Subscriber = FindDeviceSubsystem<USubsonicControlBusMixSubscriber>(DeviceKey);
			return Subscriber && Subscriber->IsMixActive(Name);
		}

		void DeactivateInstancedMixes(::Audio::FDeviceId DeviceId)
		{
			if (DeviceId == INDEX_NONE)
			{
				return;
			}

			Core::FExecutorScopeKey DeviceKey;
			DeviceKey.DeviceId = DeviceId;
			USubsonicControlBusMixSubscriber* Subscriber = FindDeviceSubsystem<USubsonicControlBusMixSubscriber>(DeviceKey);
			if (Subscriber)
			{
				Subscriber->DeactivateAllMixes();
			}
		}

	} // namespace ControlBusMixAction
#endif // WITH_EDITOR
} // namespace UE::Subsonic

#undef LOCTEXT_NAMESPACE // SubsonicActions
