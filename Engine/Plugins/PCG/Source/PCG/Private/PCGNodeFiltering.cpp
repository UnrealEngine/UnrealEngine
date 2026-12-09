// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGNodeFiltering.h"

#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGNodeRestrictions.h"
#include "PCGSettings.h"

#include "Algo/AllOf.h"

#if WITH_EDITOR
#include "Editor/PCGGraphCustomization.h"

#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#endif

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
#if !WITH_EDITOR
	// Outside the editor only the host-level restrictions apply (the graph context is editor data), so an empty
	// registry allows everything without paying for the CDO fetch and capability query below.
	if (!FPCGNodeRestrictions::Get().HasRestrictions())
	{
		return true;
	}
#endif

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

#if !WITH_EDITOR
	// Outside the editor only the host-level restrictions apply; an empty registry clears nothing.
	if (!FPCGNodeRestrictions::Get().HasRestrictions())
	{
		return;
	}
#endif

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

bool AreGraphNodesAllowed(const UPCGGraph* InGraph, TArray<FPCGGraphNodeDenial>* OutDenials)
{
	if (!InGraph)
	{
		return true;
	}

#if !WITH_EDITOR
	// Outside the editor only the host-level restrictions apply; an empty registry allows everything.
	if (!FPCGNodeRestrictions::Get().HasRestrictions())
	{
		return true;
	}
#endif

	const TArray<UPCGNode*>& Nodes = InGraph->GetNodes();
	if (Nodes.IsEmpty())
	{
		return true;
	}

	TArray<const UClass*> SettingsClasses;
	SettingsClasses.Reserve(Nodes.Num());
	for (const UPCGNode* Node : Nodes)
	{
		const UPCGSettings* Settings = Node ? Node->GetSettings() : nullptr;
		SettingsClasses.Add(Settings ? Settings->GetClass() : nullptr);
	}

	TArray<bool> Allowed;
	Allowed.Init(true, Nodes.Num());
	FilterAllowedNodeClasses(SettingsClasses, InGraph, Allowed);
	
	if (!OutDenials)
	{
		return Algo::AllOf(Allowed);
	}
	
	bool bAllAllowed = true;
	for (const auto& [bAllowed, Node] : UE::Zip(Allowed, Nodes))
	{
		bAllAllowed &= bAllowed;
		
		if (!bAllowed && Node)
		{
			// Re-run the single-class query only to recover the denial reason.
			FPCGGraphNodeDenial& Denial = OutDenials->Emplace_GetRef();
			Denial.Node = Node;

			const UPCGSettings* Settings = Node->GetSettings();
			IsNodeAllowed(Settings ? Settings->GetClass() : nullptr, InGraph, &Denial.DenialInfo);
		}
	}
	
	return bAllAllowed;
}

#if WITH_EDITOR
bool IsNodeVisible(TSubclassOf<UPCGSettings> InSettingsClass, const UPCGGraph* InGraph, const FPCGGraphEditorCustomization* InCustomization)
{
	if (!IsNodeAllowed(InSettingsClass, InGraph))
	{
		return false;
	}

	if (!InSettingsClass)
	{
		return true;
	}

	const FPCGGraphEditorCustomization* Customization = InCustomization ? InCustomization : (InGraph ? &InGraph->GraphCustomization : nullptr);
	if (Customization && Customization->FiltersSettings() && Customization->FilterSettings(InSettingsClass))
	{
		return false;
	}

	if (FClassViewerModule* ClassViewerModule = FModuleManager::GetModulePtr<FClassViewerModule>("ClassViewer"))
	{
		if (const TSharedPtr<IClassViewerFilter>& GlobalClassFilter = ClassViewerModule->GetGlobalClassViewerFilter())
		{
			return GlobalClassFilter->IsClassAllowed(FClassViewerInitializationOptions(), InSettingsClass.Get(), ClassViewerModule->CreateFilterFuncs());
		}
	}

	return true;
}

void FilterVisibleNodeClasses(
	TConstArrayView<UClass*> InSettingsClasses,
	const UPCGGraph* InGraph,
	TArrayView<bool> InOutVisible,
	const FPCGGraphEditorCustomization* InCustomization)
{
	const TArray<const UClass*> ConstSettingsClasses(InSettingsClasses.GetData(), InSettingsClasses.Num());
	FilterAllowedNodeClasses(ConstSettingsClasses, InGraph, InOutVisible);

	const FPCGGraphEditorCustomization* Customization = InCustomization ? InCustomization : (InGraph ? &InGraph->GraphCustomization : nullptr);
	if (Customization && Customization->FiltersSettings())
	{
		for (int32 Index = 0; Index < InSettingsClasses.Num(); ++Index)
		{
			if (InOutVisible[Index] && InSettingsClasses[Index] && Customization->FilterSettings(InSettingsClasses[Index]))
			{
				InOutVisible[Index] = false;
			}
		}
	}

	if (FClassViewerModule* ClassViewerModule = FModuleManager::GetModulePtr<FClassViewerModule>("ClassViewer"))
	{
		if (const TSharedPtr<IClassViewerFilter>& GlobalClassFilter = ClassViewerModule->GetGlobalClassViewerFilter())
		{
			const TSharedRef<FClassViewerFilterFuncs> ClassFilterFuncs = ClassViewerModule->CreateFilterFuncs();
			const FClassViewerInitializationOptions ClassViewerOptions;
			for (int32 Index = 0; Index < InSettingsClasses.Num(); ++Index)
			{
				if (InOutVisible[Index] && InSettingsClasses[Index] && !GlobalClassFilter->IsClassAllowed(ClassViewerOptions, InSettingsClasses[Index], ClassFilterFuncs))
				{
					InOutVisible[Index] = false;
				}
			}
		}
	}
}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE
