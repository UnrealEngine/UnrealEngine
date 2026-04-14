// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Range.h"
#include "MVVM/ViewModelPtr.h"

class FSequencer;
class ISequencer;
struct FFrameNumber;
struct FFrameTime;
struct FSequencerSelectedKey;

namespace UE::Sequencer
{
	class FChannelModel;
}

namespace UE::Sequencer::KeyHelperUtils
{

/**
 * Collects sequencer keys within the specified time range from the given channel models
 * and adds them to the output set of selected keys.
 *
 * @param InWeakChannelModels The set of weak pointers to channel models from which keys will be collected.
 * @param InRange The range of time used to filter the keys for collection.
 * @param OutSelectedKeys The set where the collected keys will be stored.
 */
void CollectKeysRelativeToTime(const TSet<TWeakViewModelPtr<FChannelModel>>& InWeakChannelModels
	, const TRange<FFrameNumber>& InRange, TSet<FSequencerSelectedKey>& OutSelectedKeys);

/**
 * Transforms the selected keys by applying a time delta and an optional scaling factor.
 * Updates the affected sections' bounds and notifies the sequencer of changes.
 *
 * @param InSequencer The sequencer instance used to transform the keys.
 * @param InKeys The set of selected keys to transform.
 * @param InDeltaTime The time delta used for translating the keys.
 * @param InScale The scaling factor applied to the keys.
 */
void TransformKeySelection(ISequencer& InSequencer
	, const TSet<FSequencerSelectedKey>& InKeys
	, const FFrameTime& InDeltaTime
	, const float InScale);

/**
 * Transforms either the selected keys or a relative set of keys based on a time delta and scaling factor.
 * If no selected keys are provided, keys relative to the specified time range will be collected and transformed.
 *
 * @param InSequencer The sequencer instance used to transform the keys.
 * @param InWeakChannels A set of weak pointers to channel models that define the scope for collecting keys.
 * @param InSelectedKeys A set of keys explicitly selected for transformation.
 * @param InDeltaTime The time delta used for translating the keys.
 * @param InScale The scaling factor applied to the keys.
 * 
 * @return True if keys were successfully transformed, false otherwise.
 */
bool TransformSelectedOrRelativeKeys(ISequencer& InSequencer
	, const TSet<TWeakViewModelPtr<FChannelModel>>& InWeakChannels
	, const TSet<FSequencerSelectedKey>& InSelectedKeys
	, const FFrameTime InDeltaTime
	, const float InScale);

} // namespace UE::Sequencer::KeyHelperUtils
