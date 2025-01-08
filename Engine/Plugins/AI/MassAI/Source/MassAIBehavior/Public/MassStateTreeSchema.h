// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTreeSchema.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeSchema.generated.h"

/**
 * StateTree for Mass behaviors.
 */
UCLASS(BlueprintType, EditInlineNew, CollapseCategories, meta = (DisplayName = "Mass Behavior", CommonSchema))
class MASSAIBEHAVIOR_API UMassStateTreeSchema : public UStateTreeSchema
{
	GENERATED_BODY()

public:
	/** Fetches a read-only view of the Mass-relevant requirements of the associated StateTee */
	const TArray<FMassStateTreeDependency>& GetDependencies() const;

protected:
	virtual bool IsStructAllowed(const UScriptStruct* InScriptStruct) const override;
	virtual bool IsExternalItemAllowed(const UStruct& InStruct) const override;
	virtual bool Link(FStateTreeLinker& Linker) override;

protected:
	/**
	 * The Mass-relevant requirements of the associated StateTee, collected during StateTree's linking
	 * @see UStateTree::Link
	 * @see UMassStateTreeSchema::Link
	 */
	UPROPERTY(Transient)
	TArray<FMassStateTreeDependency> Dependencies;
};

//-----------------------------------------------------------------------------
// INLINE
//-----------------------------------------------------------------------------
inline const TArray<FMassStateTreeDependency>& UMassStateTreeSchema::GetDependencies() const
{
	return Dependencies;
}
