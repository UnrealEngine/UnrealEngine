// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PropertyBindingTypes.h"
#include "StateTreeEditorResult.h"
#include "StateTreeBindingQuery.generated.h"

#define UE_API STATETREEEDITORMODULE_API

class FProperty;
class IPropertyBindingBindingCollectionOwner;
struct FPropertyBindingPath;

/** Compatibility grade and diagnostics for a StateTree property binding. */
USTRUCT(BlueprintType)
struct FStateTreeBindingCompatibilityResult : public FStateTreeEditorDiagnostics
{
	GENERATED_BODY()

	[[nodiscard]] static FStateTreeBindingCompatibilityResult MakeCompatible(EPropertyCompatibility InCompatibility = EPropertyCompatibility::Compatible)
	{
		checkf(InCompatibility == EPropertyCompatibility::Compatible || InCompatibility == EPropertyCompatibility::Promotable,
			TEXT("A compatible binding result must describe an exact match or a supported promotion."));
		FStateTreeBindingCompatibilityResult Result;
		Result.Compatibility = InCompatibility;
		return Result;
	}

	[[nodiscard]] static FStateTreeBindingCompatibilityResult MakeIncompatible(const FText& InMessage)
	{
		FStateTreeBindingCompatibilityResult Result;
		Result.Messages.Emplace(EMessageSeverity::Error, nullptr, FStateTreeBindableStructDesc(), InMessage);
		return Result;
	}

	/** Both exact matches and numeric promotions can be bound. */
	bool IsCompatible() const
	{
		return Compatibility != EPropertyCompatibility::Incompatible;
	}

	UPROPERTY(BlueprintReadOnly, Category = "StateTree")
	EPropertyCompatibility Compatibility = EPropertyCompatibility::Incompatible;
};

/** StateTree property-binding compatibility and target eligibility. */
namespace UE::StateTree::Editor::Bindings
{
	/**
	 * @return whether InTargetPath can receive a binding, with a diagnostic on refusal.
	 * @note Node definitions only support property refs and delegate listeners.
	 * @note Usage is inherited from the first property in the path; Input and Context only bind at that level.
	 */
	[[nodiscard]] UE_API FStateTreeEditorResult CanBeBindingTarget(
		const IPropertyBindingBindingCollectionOwner& InBindingsOwner,
		const FPropertyBindingPath& InTargetPath);

	/** Returns the copy compatibility without constructing refusal diagnostics, for candidate filtering. */
	[[nodiscard]] UE_API EPropertyCompatibility GetPropertyCompatibility(
		const FProperty& InSourceProperty,
		const FProperty& InTargetProperty,
		const void* InSourceValue,
		const void* InTargetValue);

	/** Returns output-to-destination compatibility without constructing refusal diagnostics. */
	[[nodiscard]] UE_API EPropertyCompatibility GetOutputPropertyCompatibility(
		const FProperty& InOutputProperty,
		const FProperty& InDestinationProperty);

	/**
	 * @return compatibility of a source value copied into the target, with diagnostics when incompatible.
	 * @note AnyEnum and PropertyRef targets require InTargetValue; unavailable values are incompatible.
	 * @note For output bindings use AreOutputPropertiesCompatible.
	 */
	[[nodiscard]] UE_API FStateTreeBindingCompatibilityResult ArePropertiesCompatible(
		const FProperty& InSourceProperty,
		const FProperty& InTargetProperty,
		const void* InSourceValue,
		const void* InTargetValue);

	/**
	 * @param InOutputProperty the node's Output property, which the copy reads from.
	 * @param InDestinationProperty where the output is written, usually a tree or state parameter.
	 * @return compatibility of the output copied into its destination, with diagnostics when incompatible.
	 * @note Delegate and property-ref structs cannot participate in output bindings.
	 */
	[[nodiscard]] UE_API FStateTreeBindingCompatibilityResult AreOutputPropertiesCompatible(
		const FProperty& InOutputProperty,
		const FProperty& InDestinationProperty);

	/** Returns whether the property supplies a StateTree delegate event. Null properties return false. */
	[[nodiscard]] UE_API bool IsDelegateDispatcherProperty(const FProperty* InProperty);

	/** Returns whether the property listens for a StateTree delegate event. Null properties return false. */
	[[nodiscard]] UE_API bool IsDelegateListenerProperty(const FProperty* InProperty);
}

#undef UE_API
