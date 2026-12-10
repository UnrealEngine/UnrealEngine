// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class UClass;
class UTakeRecorderRelevancyEvaluator;
struct FInstancedPropertyBag;

/**
 * An evaluator's settings are its properties that can be edited per instance: C++ properties marked EditAnywhere or
 * EditInstanceOnly, and Blueprint variables marked Instance Editable. Rule set definitions store them in a property bag, matched to
 * the evaluator's properties by name. Instanced sub-object properties are not settings, as a property bag would share one
 * sub-object between evaluators. Settings of a type a property bag cannot hold are not stored. Experimental.
 */
namespace UE::TakesCore
{

/**
 * Makes InOutSettings hold one entry per setting of InEvaluatorClass. Entries that still match a setting keep their value. New
 * entries take the class default value. Does nothing if the layout already matches.
 *
 * @param InEvaluatorClass	Class whose settings to mirror. Null empties the settings.
 * @param InOutSettings		Settings to update.
 */
void SyncEvaluatorSettingsLayout(const UClass* InEvaluatorClass, FInstancedPropertyBag& InOutSettings);

/**
 * Copies settings into an evaluator. Settings with no matching property are skipped.
 *
 * @param InSettings			Settings to copy.
 * @param InOutEvaluator		Evaluator to copy into.
 * @param InPreviousSettings	Settings last copied into the evaluator. A setting whose value on the evaluator differs from this was
 *								changed on the evaluator, so it is kept. Null copies every setting.
 */
void ApplyEvaluatorSettings(const FInstancedPropertyBag& InSettings, UTakeRecorderRelevancyEvaluator& InOutEvaluator, const FInstancedPropertyBag* InPreviousSettings);

} // namespace UE::TakesCore
