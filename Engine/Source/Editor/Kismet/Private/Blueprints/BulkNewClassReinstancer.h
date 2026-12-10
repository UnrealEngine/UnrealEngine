// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/IClassReinstancer.h"
#include "Containers/ArrayView.h"
#include "Containers/Utf8String.h"
#include "Hash/Blake3.h"
#include "Templates/SharedPointer.h"

class FBlueprintCompileReinstancer;
class FKismetCompilerContext;

namespace UE::Private
{

struct FBulkNewClassReinstancer : public IClassReinstancer
{
	FBulkNewClassReinstancer(TArray<UClass*>& InOutClasses);
	virtual ~FBulkNewClassReinstancer();
	virtual void DoReinstance(const TMap<UClass*, UClass*>& OldClassToNewClass) override;

	/**
	 * Makes a class with the layout Class had before its super was recompiled, OldSuper being the copy of the super that
	 * keeps the old layout, and moves Class's objects, default object included, to it, so that the collector, destruction
	 * and reinstancing read them by the layout they were made with. It is what the REINST_ copy of a Blueprint class is
	 * for its objects, for a class the compilation manager cannot duplicate (one no Blueprint generates). Null, with
	 * nothing moved, when the layout does not come out the same.
	 */
	static UClass* MoveObjectsToOldLayoutClass(UClass* Class, UClass* OldSuper);
private:
	static void ReparentHierarchiesFast(const TMap<UClass*, UClass*>& OldClassToNewClass);
	void MapIdenticalClasses(const TMap<UClass*, UClass*>& OldClassToNewClass, TMap<UClass*, UClass*>& OutOldToNewFastReinstancing);
	void StoreIdentities(TArrayView<UClass*> InClasses);
	FBlake3Hash CalculateClassIdentity(const UClass* ForClass);

	TMap<UClass*, FBlake3Hash> OriginalClassIdentities;
	// This is typically not populated, and is only used when BP.bPrintFastReinstancingMismatches
	// is set:
	TMap<FString, FUtf8String> DebugClassIdentity;
};

}
