// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "EntityStreamingFwd.h"
#include "Compiler/GraphCompiler.h"
#include "Streaming/EntityInitializer.h"

#if WITH_EDITOR
#include "WorldCookPackageSplitter.h"
#endif

/**
 * IEntityStreamingCellInterface
 */
class IEntityStreamingCellInterface
#if WITH_EDITOR
	: public FGraphCompiler::ILinker
	, public FWorldCookPackageSplitter::ISubSplitter
#endif // WITH_EDITOR
{
public:
	virtual ~IEntityStreamingCellInterface()
	{}

#if WITH_EDITOR
	virtual FWorldCookPackageSplitter::ISubSplitter* MakeCookPackageSplitter() = 0;
	virtual void ReleaseCookPackageSplitter(TNotNull<FWorldCookPackageSplitter::ISubSplitter*> CookPackageSplitter) = 0;
#endif // WITH_EDITOR

	virtual void AddReferencedObjects(FReferenceCollector& Collector) = 0;
};