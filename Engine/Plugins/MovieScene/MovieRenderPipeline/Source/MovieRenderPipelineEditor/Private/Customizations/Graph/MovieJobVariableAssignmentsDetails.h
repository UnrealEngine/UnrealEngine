// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PropertyBagDetails.h"

#include "MovieJobVariableAssignmentsDetails.generated.h"

namespace UE::MovieRenderPipelineEditor::Private
{
	/**
	 * Returns true if every variable assignment bag edited through InBagProperty (the FInstancedPropertyBag property of one or more
	 * UMovieJobVariableAssignmentContainer) has its override toggle named InOverrideToggleName enabled.
	 */
	bool IsOverrideEnabledInAllBags(const TSharedPtr<IPropertyHandle>& InBagProperty, const FName InOverrideToggleName);

	/** Sets the override toggle named InOverrideToggleName to bInIsEnabled in every bag edited through InBagProperty, in one transaction. */
	void SetOverrideEnabledInAllBags(const TSharedPtr<IPropertyHandle>& InBagProperty, const FName InOverrideToggleName, const bool bInIsEnabled);

	/**
	 * Returns true if, in any of the UMovieJobVariableAssignmentContainer objects edited through InPropertyHandle (the handle of a
	 * variable's property in the containers' property bag), the variable's override is enabled and its value differs from the
	 * inherited value (see UMovieJobVariableAssignmentContainer::GetInheritedValueSerializedString()).
	 */
	bool IsVariableAssignmentResetToInheritedVisible(const TSharedPtr<IPropertyHandle>& InPropertyHandle);

	/**
	 * Returns true if a variable's value isn't used, ie, if, in any of the UMovieJobVariableAssignmentContainer objects edited through
	 * InPropertyHandle, the variable's value differs from the value that renders (see
	 * UMovieJobVariableAssignmentContainer::FindAssignmentsUsedForEvaluation()) because its override is disabled, or because the shot's own
	 * enabled override of the same variable takes precedence over it. An indicator is shown on the variable's row in that case.
	 */
	bool IsVariableAssignmentValueUnused(const TSharedPtr<IPropertyHandle>& InPropertyHandle);

	/**
	 * Gets the tooltip for the indicator shown on a variable's row when its value isn't used (see IsVariableAssignmentValueUnused()),
	 * which gives the value that renders and where it comes from. Returns empty text if the value is used (or matches the value that
	 * renders) in every container.
	 */
	FText GetUnusedVariableAssignmentValueText(const TSharedPtr<IPropertyHandle>& InPropertyHandle);

	/**
	 * Resets the variable edited through InPropertyHandle to its inherited value in every container where the variable's override is
	 * enabled, in one transaction. The overrides stay enabled.
	 */
	void ResetVariableAssignmentToInherited(const TSharedPtr<IPropertyHandle>& InPropertyHandle);
}

/**
 * Builds the rows for the property bag of UMovieJobVariableAssignmentContainer, which may be shown for several containers (eg, the
 * containers of several selected jobs) at once. Each variable's override toggle shows as enabled only if the override is enabled in every
 * container, and changing it sets the same state in all of them. Reset to Default on a variable's row resets the value to the value the
 * variable inherits (eg, the graph variable's default) rather than to the value type's default (false, empty, zero, ...). A dot in front of
 * a variable's name flags a row whose value isn't the value that renders (eg, a disabled override whose value differs from the inherited
 * value).
 */
class FMovieJobVariableAssignmentsInstanceDataDetails : public FPropertyBagInstanceDataDetails
{
public:
	explicit FMovieJobVariableAssignmentsInstanceDataDetails(const FConstructParams& InConstructParams);

	//~ Begin FPropertyBagInstanceDataDetails interface
	virtual void OnChildRowAdded(IDetailPropertyRow& ChildRow) override;
	//~ End FPropertyBagInstanceDataDetails interface

private:
	/** The FInstancedPropertyBag property of the containers being edited. */
	TSharedPtr<IPropertyHandle> BagProperty;
};

/**
 * Property bag details extension which makes the bag use FMovieJobVariableAssignmentsInstanceDataDetails. Applied to a bag's property handle
 * through the ExtensionClass instance metadata.
 */
UCLASS()
class UMovieJobVariableAssignmentsDetailsExtension : public UPropertyBagDetailsExtension
{
	GENERATED_BODY()

public:
	//~ Begin UPropertyBagDetailsExtension interface
	virtual TSharedRef<FPropertyBagInstanceDataDetails> CreateInstanceDataDetails(const FPropertyBagInstanceDataDetails::FConstructParams& InConstructParams) const override;
	//~ End UPropertyBagDetailsExtension interface
};
