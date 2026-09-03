// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Layout/Visibility.h"
#include "Templates/SharedPointer.h"

class ISequencer;
struct FToolMenuSection;
namespace UE::Sequencer { class FChannelModel; }

namespace UE::ControlRig::SimpleView
{

/** Registers the Control Rig extensions to the sequencer simple view, for the lifetime of the Control Rig editor module */
class FSequencerSimpleViewExtension
{
public:
	static void Register();
	static void Unregister();

private:
	static void AddSequencerToolbarMenuExtension();
	static void RemoveSequencerToolbarMenuExtension();

	static void AddAnimLayersComboBox(FToolMenuSection& InSection);

	static bool SupportsAnimLayerComboBox(const TWeakPtr<ISequencer> InWeakSequencer);
	static EVisibility GetAnimLayerComboBoxVisibility(const TWeakPtr<ISequencer> InWeakSequencer);

	static void AddSequencerSimpleViewChannelFilters();
	static void RemoveSequencerSimpleViewChannelFilters();

	static bool IsChannelVisibleForAnimLayers(ISequencer& InSequencer, const Sequencer::FChannelModel& InChannelModel);
	static bool IsChannelVisibleForAnimDetails(ISequencer& InSequencer, const Sequencer::FChannelModel& InChannelModel);

	static void OnAnimDetailsSelectionChanged();
	static void OnAnimDetailsOptionChanged(const FName InPropertyName);

	static void AddAdditionalSelectedViewModels();
	static void RemoveAdditionalSelectedViewModels();
};

} // namespace UE::ControlRig::SimpleView
