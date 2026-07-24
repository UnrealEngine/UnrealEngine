// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessEngineTestUtils.h"
#include "NessEngineBindings.h"
#include "NessRoundtripTest.h"
#include "NessTestBindings.h"

namespace UE::Ness
{

void BindAllTypes(EBindMode Mode, EBatchType BatchType)
{
	SchemaBindAllTypes(Mode, BatchType);
	CustomBindEngineTypes(Mode);
	CustomBindAnimationTypes(Mode);
	CustomBindNiagaraTypes(Mode);
	CustomBindStateTreeTypes(Mode);
	CustomBindRigVMTypes(Mode);
	CustomBindTestTypes(Mode);
}

} // namespace UE::Ness