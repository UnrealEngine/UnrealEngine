// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPtr.h"

class UObject;
struct FToolMenuContext;

class FAudioPropertiesSheetBuilderInstantiator : public TSharedFromThis<FAudioPropertiesSheetBuilderInstantiator>
{
public:
	void ExtendContentBrowserSelectionMenu();

	//Opens one builder window per source object, after the object loads
	void CreateBuilderWidget(TArrayView<TSoftObjectPtr<UObject>> SourceObjects);

private:
	void ExecuteCreateBuilderWidget(const FToolMenuContext& MenuContext);
	void SourceObjectAsyncLoadComplete(TSoftObjectPtr<UObject> LoadedObject);
};
