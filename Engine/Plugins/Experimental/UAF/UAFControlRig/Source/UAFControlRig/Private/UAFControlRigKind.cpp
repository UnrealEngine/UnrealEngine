// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFControlRigKind.h"

#include "AssetRegistry/AssetData.h"
#include "ControlRigAssetReference.h"
#include "Rigs/FKControlRig.h"
#include "Units/Execution/RigUnit_InverseExecution.h"

namespace UE::UAF::ControlRig
{
	namespace Private
	{
		// Recomputed from the compiled rig on every save, and declared AssetRegistrySearchable on
		// UControlRigBlueprint, UControlRigBlueprintGeneratedClass and UControlRigRuntimeAsset. A bool
		// tag, so a FARFilter can match it directly
		static const TCHAR* SupportsInversionTag = TEXT("bSupportsInversion");

		// The rig's event list, also AssetRegistrySearchable. Read as a fallback for an asset saved
		// before bSupportsInversion was written
		static const TCHAR* SupportedEventNamesTag = TEXT("SupportedEventNames");

		// A rig saved before the event was renamed carries this in place of
		// FRigUnit_InverseExecution::EventName. A loaded rig never does, because the remap runs on load
		static const TCHAR* LegacyBackwardsSolveEventName = TEXT("Inverse");

		// Whether EventNames holds a Backwards Solve entry, under either the current or the legacy name.
		// The tag exports one comma separated string, and an entry can carry decoration around the name,
		// so each entry is tested as a substring. This mirrors the Sequencer bake filter
		static bool HasBackwardsSolveEvent(const FString& EventNames)
		{
			const FString CurrentName = FRigUnit_InverseExecution::EventName.ToString();

			TArray<FString> Names;
			EventNames.ParseIntoArray(Names, TEXT(","), true);

			for (const FString& Name : Names)
			{
				if (Name.Contains(CurrentName) || Name.Contains(LegacyBackwardsSolveEventName))
				{
					return true;
				}
			}

			return false;
		}

		static EUAFControlRigKind ToKind(bool bSupportsBackwardsSolve)
		{
			return bSupportsBackwardsSolve ? EUAFControlRigKind::Modifier : EUAFControlRigKind::Generator;
		}
	}

	EUAFControlRigKind GetControlRigKind(const FControlRigAssetStrongReference& Reference)
	{
		if (!Reference.IsValid())
		{
			return EUAFControlRigKind::Generator;
		}

		// A FK rig drives its controls from the incoming pose without declaring a Backwards Solve event,
		// so the event test alone would report it as a Generator. Sequencer special cases it the same way
		if (Reference.GetRigClass() == UFKControlRig::StaticClass())
		{
			return EUAFControlRigKind::Modifier;
		}

		// A loaded rig reports the events of the compiled rig, so only the current name can appear
		return Private::ToKind(Reference.GetSupportedEvents().Contains(FRigUnit_InverseExecution::EventName));
	}

	TOptional<EUAFControlRigKind> GetControlRigKind(const FAssetData& AssetData)
	{
		const FAssetDataTagMapSharedView::FFindTagResult SupportsInversion = AssetData.TagsAndValues.FindTag(Private::SupportsInversionTag);
		if (SupportsInversion.IsSet())
		{
			return Private::ToKind(SupportsInversion.GetValue().ToBool());
		}

		const FAssetDataTagMapSharedView::FFindTagResult EventNames = AssetData.TagsAndValues.FindTag(Private::SupportedEventNamesTag);
		if (EventNames.IsSet())
		{
			return Private::ToKind(Private::HasBackwardsSolveEvent(EventNames.GetValue()));
		}

		return TOptional<EUAFControlRigKind>();
	}
}
