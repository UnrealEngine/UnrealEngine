// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

struct FChooserEvaluationContext;
struct FUAFAssetInstance;

namespace UE::UAF::Private
{

// Returns the first UAF asset instance in the chooser context's parameters, or null if there is none.
FUAFAssetInstance* GetFirstUAFAssetInstance(FChooserEvaluationContext& Context);

}
