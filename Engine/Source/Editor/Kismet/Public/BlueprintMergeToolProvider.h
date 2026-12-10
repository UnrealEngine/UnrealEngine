// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

class UBlueprint;
class UPackage;
class SDockTab;
class FBlueprintEditor;

namespace EMergeResult
{
	enum Type
	{
		Unknown,
		Completed,
		Cancelled,
	};
}
DECLARE_DELEGATE_TwoParams(FOnMergeResolved, UPackage*, EMergeResult::Type);

/**
 * Provider interface owned by Kismet for generating the Blueprint merge tool widget.
 * Implemented and registered by the Merge module at startup so Kismet does not depend on Merge.
 */
class IBlueprintMergeToolProvider
{
public:
	virtual ~IBlueprintMergeToolProvider() = default;

	virtual TSharedPtr<SDockTab> GenerateMergeWidget(const UBlueprint& Object, TSharedRef<FBlueprintEditor> Editor) = 0;
	virtual TSharedPtr<SDockTab> GenerateMergeWidget(const UBlueprint* BaseBlueprint, const UBlueprint* RemoteBlueprint, const UBlueprint* LocalBlueprint, const FOnMergeResolved& MergeResolutionCallback, TSharedRef<FBlueprintEditor> Editor) = 0;

	static KISMET_API void Set(IBlueprintMergeToolProvider* InProvider);
	static KISMET_API IBlueprintMergeToolProvider* Get();
};
