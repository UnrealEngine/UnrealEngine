// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Signing/ISigningSetupWorkflow.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AssetProvenance
{
/** Suspends automatic signing setup for its lifetime. The only way to suspend it. Nests. */
class FScopedAutoSigningSetUpSuspension : public FNoncopyable
{
public:

	explicit FScopedAutoSigningSetUpSuspension(ISigningSetupWorkflow& InWorkflow UE_LIFETIMEBOUND)
		: Workflow(InWorkflow)
	{
		Workflow.SuspendAutoSetUp();
	}

	~FScopedAutoSigningSetUpSuspension()
	{
		Workflow.ResumeAutoSetUp();
	}

private:

	ISigningSetupWorkflow& Workflow;
};
}
