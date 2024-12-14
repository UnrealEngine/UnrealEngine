// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"

#include "IOptimusDeformerGeometryReadbackProvider.generated.h"


class UOptimusDeformerInstance;
struct FMeshDescription;

UINTERFACE()
class OPTIMUSCORE_API UOptimusDeformerGeometryReadbackProvider :
	public UInterface
{
	GENERATED_BODY()
};


class IOptimusDeformerGeometryReadbackProvider
{
	GENERATED_BODY()

public:
	virtual bool RequestReadbackDeformerGeometry(TFunction<void(const FMeshDescription&)> InOnReadbackCompleted_AnyThread) = 0;
	virtual void Abort_RenderThread() = 0;
};
