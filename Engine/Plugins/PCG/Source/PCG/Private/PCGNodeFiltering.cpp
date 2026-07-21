// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGNodeFiltering.h"

#include "PCGGraph.h"
#include "PCGNodeRestrictions.h"
#include "PCGSettings.h"

#define LOCTEXT_NAMESPACE "PCGNodeFiltering"

namespace PCGNodeFiltering
{
namespace Helpers
{
	FText GetCapabilitiesText(EPCGNodeCapabilities InCapabilities)
	{
		const UEnum* CapabilitiesEnum = StaticEnum<EPCGNodeCapabilities>();
		check(CapabilitiesEnum);

		TArray<FText> CapabilityNames;
		for (int32 EnumIndex = 0; EnumIndex < CapabilitiesEnum->NumEnums() - 1; ++EnumIndex)
		{
			const int64 EnumValue = CapabilitiesEnum->GetValueByIndex(EnumIndex);

			// Only report single-bit entries so convenience masks don't duplicate their contained flags.
			if (EnumValue != 0 && FMath::CountBits64(static_cast<uint64>(EnumValue)) == 1 && (static_cast<int64>(InCapabilities) & EnumValue) == EnumValue)
			{
				CapabilityNames.Add(CapabilitiesEnum->GetDisplayNameTextByIndex(EnumIndex));
			}
		}

		return FText::Join(LOCTEXT("CapabilitiesSeparator", ", "), CapabilityNames);
	}
}

FText FPCGNodeDenialInfo::GetDescription() const
{
	switch (Reason)
	{
	case EPCGNodeDenialReason::GraphContext:
		if (OffendingCapabilities != EPCGNodeCapabilities::None)
		{
			return FText::Format(LOCTEXT("DeniedByGraphContextCapabilities", "This node is not available in graphs with this usage context (banned capabilities: {0})."), Helpers::GetCapabilitiesText(OffendingCapabilities));
		}
		else
		{
			return LOCTEXT("DeniedByGraphContext", "This node is not available in graphs with this usage context.");
		}
	case EPCGNodeDenialReason::HostRestriction:
		if (OffendingCapabilities != EPCGNodeCapabilities::None)
		{
			return FText::Format(LOCTEXT("DeniedByHostCapabilities", "This node is not permitted in the current editor environment (banned capabilities: {0})."), Helpers::GetCapabilitiesText(OffendingCapabilities));
		}
		else
		{
			return LOCTEXT("DeniedByHost", "This node is not permitted in the current editor environment.");
		}
	default:
		return FText::GetEmpty();
	}
}

bool IsNodeAllowed(TSubclassOf<UPCGSettings> InSettingsClass, const UPCGGraph* InGraph, FPCGNodeDenialInfo* OutDenialInfo)
{
	const UClass* SettingsClass = InSettingsClass.Get();
	const UPCGSettings* SettingsCDO = SettingsClass ? SettingsClass->GetDefaultObject<UPCGSettings>() : nullptr;
	if (!SettingsCDO)
	{
		return true;
	}

	// @todo_pcg: Need to verify that CDO is good enough (and if we should use preconfigured settings instead?)
	const EPCGNodeCapabilities Capabilities = SettingsCDO->GetNodeCapabilities();

	// Hard level: host environment restrictions apply regardless of the graph.
	EPCGNodeCapabilities OffendingCapabilities = EPCGNodeCapabilities::None;
	if (!FPCGNodeRestrictions::Get().IsNodeClassAllowed(SettingsClass, Capabilities, &OffendingCapabilities))
	{
		if (OutDenialInfo)
		{
			OutDenialInfo->Reason = EPCGNodeDenialReason::HostRestriction;
			OutDenialInfo->OffendingCapabilities = OffendingCapabilities;
		}

		return false;
	}

#if WITH_EDITOR
	// Context level: the default profile always applies, combined with the graph's specific profile (named or per-usage).
	// The declared usage/domain only exists in editor data; enforcement against the actual execution context happens at schedule time.
	if (InGraph)
	{
		const FPCGNodeRestrictions& Restrictions = FPCGNodeRestrictions::Get();
		const FPCGNodeRestrictionProfile* GraphProfile = Restrictions.GetProfileForGraph(InGraph);

		EPCGNodeCapabilities ContextOffendingCapabilities = EPCGNodeCapabilities::None;
		if (!Restrictions.GetDefaultProfile().IsClassAllowed(SettingsClass, Capabilities, &ContextOffendingCapabilities) ||
			(GraphProfile && !GraphProfile->IsClassAllowed(SettingsClass, Capabilities, &ContextOffendingCapabilities)))
		{
			if (OutDenialInfo)
			{
				OutDenialInfo->Reason = EPCGNodeDenialReason::GraphContext;
				OutDenialInfo->OffendingCapabilities = ContextOffendingCapabilities;
			}

			return false;
		}
	}
#endif // WITH_EDITOR

	return true;
}

void FilterAllowedNodeClasses(TConstArrayView<const UClass*> InSettingsClasses, const UPCGGraph* InGraph, TArrayView<bool> InOutAllowed)
{
	check(InSettingsClasses.Num() == InOutAllowed.Num());

	// @todo_pcg: Need to verify that CDO is good enough (and if we should use preconfigured settings instead?)
	TArray<EPCGNodeCapabilities> Capabilities;
	Capabilities.Reserve(InSettingsClasses.Num());
	for (const UClass* SettingsClass : InSettingsClasses)
	{
		const UPCGSettings* SettingsCDO = SettingsClass ? SettingsClass->GetDefaultObject<UPCGSettings>() : nullptr;
		Capabilities.Add(SettingsCDO ? SettingsCDO->GetNodeCapabilities() : EPCGNodeCapabilities::None);
	}

	const FPCGNodeRestrictions& Restrictions = FPCGNodeRestrictions::Get();

	// Hard level, with filter delegates invoked once for the whole batch.
	Restrictions.FilterNodeClasses(InSettingsClasses, Capabilities, InOutAllowed);

#if WITH_EDITOR
	// Context level, with the graph's specific profile resolved once for the whole batch.
	if (InGraph)
	{
		const FPCGNodeRestrictionProfile& DefaultProfile = Restrictions.GetDefaultProfile();
		const FPCGNodeRestrictionProfile* GraphProfile = Restrictions.GetProfileForGraph(InGraph);

		for (int32 Index = 0; Index < InSettingsClasses.Num(); ++Index)
		{
			if (InOutAllowed[Index] &&
				(!DefaultProfile.IsClassAllowed(InSettingsClasses[Index], Capabilities[Index]) ||
					(GraphProfile && !GraphProfile->IsClassAllowed(InSettingsClasses[Index], Capabilities[Index]))))
			{
				InOutAllowed[Index] = false;
			}
		}
	}
#endif // WITH_EDITOR
}

#if WITH_EDITOR
bool IsNodeVisible(TSubclassOf<UPCGSettings> InSettingsClass, const UPCGGraph* InGraph)
{
	if (!IsNodeAllowed(InSettingsClass, InGraph))
	{
		return false;
	}

	// User level: the graph customization is a preference and only affects visibility, never content validity.
	if (InGraph && InSettingsClass)
	{
		const FPCGGraphEditorCustomization& Customization = InGraph->GraphCustomization;
		if (Customization.FiltersSettings() && Customization.FilterSettings(InSettingsClass))
		{
			return false;
		}
	}

	return true;
}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE
