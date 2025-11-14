// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsEngineTestUtils.h"
#include "PlainPropsEngineBindings.h"
#include "PlainPropsRoundtripTest.h"

namespace PlainProps::UE
{

void BindAllTypes(EBindMode Mode, EBatchType BatchType)
{
	SchemaBindAllTypes(Mode, BatchType);
	CustomBindEngineTypes(Mode);
	CustomBindAnimationTypes(Mode);
	CustomBindNiagaraTypes(Mode);
}

} // namespace PlainProps::UE