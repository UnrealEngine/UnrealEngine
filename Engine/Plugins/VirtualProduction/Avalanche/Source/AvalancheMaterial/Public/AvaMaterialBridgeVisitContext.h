// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaDataView.h"

#define UE_API AVALANCHEMATERIAL_API

namespace UE::Ava
{

/** Short-lived context information of a visited material */
class FMaterialBridgeVisitContext
{
public:
	FMaterialBridgeVisitContext() = default;

	explicit UE_API FMaterialBridgeVisitContext(const UObject* InContainer);
	explicit UE_API FMaterialBridgeVisitContext(const UObject* InContainer, TNotNull<const FMaterialBridgeVisitContext*> InParentContext);

	/** Container of the visited material */
	FConstDataView Container;

	/** Parent of this context for additional information (e.g. container of the container) */
	const FMaterialBridgeVisitContext* ParentContext = nullptr;
};

} // UE::Ava

#undef UE_API
