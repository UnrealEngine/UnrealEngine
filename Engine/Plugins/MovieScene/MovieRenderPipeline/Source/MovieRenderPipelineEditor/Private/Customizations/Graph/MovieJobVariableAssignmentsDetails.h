// Copyright Epic Games, Inc. All Rights Reserved.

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
}

/**
 * Builds the rows for the property bag of UMovieJobVariableAssignmentContainer, which may be shown for several containers (eg, the
 * containers of several selected jobs) at once. Each variable's override toggle shows as enabled only if the override is enabled in every
 * container, and changing it sets the same state in all of them.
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
