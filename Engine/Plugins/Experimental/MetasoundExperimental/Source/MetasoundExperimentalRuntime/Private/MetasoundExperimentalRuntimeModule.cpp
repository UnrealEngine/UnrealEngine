// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundExperimentalRuntimeModule.h"

#include "MetasoundChannelAgnosticDataSchemas.h"
#include "MetasoundDynamicInterfaceNodeUpdate.h"
#include "MetasoundExperimentalNodeUpdates.h"
#include "MetasoundFrontendModuleRegistrationMacros.h"
#include "Modules/ModuleManager.h"

void FMetasoundExperimentalRuntimeModule::StartupModule()
{
	FModuleManager::Get().LoadModule("AudioExperimentalRuntime");
	// Intentionally does NOT trigger the CAT schema load: this module loads before the Engine-aware
	// MetasoundExperimentalEngineRuntime, so loading here would lock in loose-JSON before the provider
	// is installed. EngineRuntime triggers the load after installing the provider; the lazy
	// default-format path covers no-Engine targets.
	METASOUND_REGISTER_ITEMS_IN_MODULE

#if WITH_EDITOR
	// Must follow node registration: RegisterNodeUpdates resolves each replacement's registered minor version
	// from the registry before it constructs the transform. One line per node that replaces an older registered
	// class. Keep what it hands back, it is what ShutdownModule unregisters.
	using namespace Metasound::Experimental;
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableValueNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableAbsNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableADEnvelopeNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableADSREnvelopeNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableClampNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(NodeUpdate::RegisterNodeUpdates(ConfigurableMapRangeNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableDelayNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableConversionNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableCrossfadeNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableMaxNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableMIDIToFreqNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableMinNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurablePerlinNoiseNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurablePrintLogNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableTriggerAccumulatorNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableTriggerAnyNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableTriggerCompareNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(NodeUpdate::RegisterNodeUpdates(ConfigurableTriggerOnThresholdNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableTriggerOnValueChangeNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableTriggerRouteNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableTriggerSelectNode::GetNodeUpdateSpecs()));
	NodeUpdateRegistrations.Append(DynamicInterface::RegisterNodeUpdates(ConfigurableTriggerSequenceNode::GetNodeUpdateSpecs()));
#endif // WITH_EDITOR
}

void FMetasoundExperimentalRuntimeModule::ShutdownModule()
{
	// Intentional startup/shutdown asymmetry: this module no longer *triggers* the CAT schema load
	// (that's delegated to the Engine-aware MetasoundExperimentalEngineRuntime, or the lazy
	// default-format path), but it still owns the *teardown* of the shared, process-global load state.
	// Rationale: this module is present in every target config -- including no-Engine targets where
	// EngineRuntime does not exist -- so it is the one universal teardown point. At process shutdown
	// EngineRuntime unloads before this module, so this UnloadAll is the final cleanup for the shared
	// FCatSchemaLoadState. (Selectively hot-reloading ONLY this module would unload schemas it did not
	// load and not reload them, but that is not a supported flow for this experimental plugin.)
	Metasound::UnloadAllChannelAgnosticDataSchemas();

#if WITH_EDITOR
	// Before METASOUND_UNREGISTER_ITEMS_IN_MODULE below, so no transform outlives the replacement class it
	// resolved to.
	using namespace Metasound::Experimental;
	DynamicInterface::UnregisterNodeUpdates(NodeUpdateRegistrations);
	NodeUpdateRegistrations.Empty();
#endif // WITH_EDITOR

	METASOUND_UNREGISTER_ITEMS_IN_MODULE
}

METASOUND_IMPLEMENT_MODULE_REGISTRATION_LIST
IMPLEMENT_MODULE(FMetasoundExperimentalRuntimeModule, MetasoundExperimentalRuntime);

