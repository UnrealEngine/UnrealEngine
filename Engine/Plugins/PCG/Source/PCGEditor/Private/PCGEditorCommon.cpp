// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGEditorCommon.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGEditorCommon)

namespace FPCGEditorCommon
{
	TAutoConsoleVariable<bool> CVarShowAdvancedAttributesFields(
		TEXT("pcg.graph.ShowAdvancedAttributes"),
		false,
		TEXT("Control whether advanced attributes/properties are shown in the PCG graph editor"));
}
