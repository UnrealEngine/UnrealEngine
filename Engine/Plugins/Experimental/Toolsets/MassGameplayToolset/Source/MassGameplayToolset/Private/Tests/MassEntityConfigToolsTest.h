// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassEntityTraitBase.h"
#include "MassEntityConfigToolsTest.generated.h"

// Minimal concrete traits used only by the MassEntityConfigTools spec to build deterministic
// config compositions. They add no fragments. BuildTemplate is overridden as an empty no-op
// because the base is PURE_VIRTUAL (fatal if called), and validating a config builds its template.
UCLASS(Hidden)
class UMassConfigToolsTestTraitA : public UMassEntityTraitBase
{
	GENERATED_BODY()

public:
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override
	{
	}
};

UCLASS(Hidden)
class UMassConfigToolsTestTraitB : public UMassEntityTraitBase
{
	GENERATED_BODY()

public:
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override
	{
	}
};

// Abstract trait class used only to verify that AddTrait/RemoveTrait reject non-concrete classes.
UCLASS(Abstract, Hidden)
class UMassConfigToolsTestTraitAbstract : public UMassEntityTraitBase
{
	GENERATED_BODY()

public:
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override
	{
	}
};
