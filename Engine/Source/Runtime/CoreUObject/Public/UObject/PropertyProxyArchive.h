// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*==================================================================================================
	PropertyProxyArchive.h: Simple proxy archive for serializing references to FFields from Bytecode
====================================================================================================*/

#pragma once

#include "Containers/Map.h"
#include "CoreMinimal.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "Templates/Casts.h"
#include "UObject/UnrealType.h"
#include "UObject/FieldPath.h"
#include "Serialization/ArchiveProxy.h"

/**
  * Simple proxy archive for serializing references to FFields from Bytecode
  */
class FPropertyProxyArchive : public FArchiveProxy
{
public:

	/** List of fields that could not be resolved at serialize time possibly due to their classes not being fully loaded yet */
	UStruct::FUnresolvedScriptPropertiesArray UnresolvedProperties;
	/** Current bytecode offset */
	int32& BytecodeIndex;
	/** Script container object */
	UStruct* Container;

	FPropertyProxyArchive(FArchive& InInnerArchive, int32& InBytecodeIndex, UStruct* InContainer)
		: FArchiveProxy(InInnerArchive)
		, BytecodeIndex(InBytecodeIndex)
		, Container(InContainer)
	{
		ArIsFilterEditorOnly = InnerArchive.ArIsFilterEditorOnly;
		for (TFieldIterator<FField> It(Container, EFieldIterationFlags::Default); It; ++It)
		{
			// using FindOrAdd instead of Add so first match is prioritized in the case of name collisions.
			// this is an extremely rare scenario and not supported but FindOrAdd matches the legacy behavior of FindProperty returning the first match
			ContainerFieldsByName.FindOrAdd(It->GetFName(), *It);
		}
	}
	virtual FArchive& operator<<(FField*& Value) override
	{
		if (!IsPersistent() || IsObjectReferenceCollector())
		{
			// For reference collectors (like FArchiveReplaceFieldReferences): fully serialize the entire field to find all of its UObject references
			InnerArchive << Value;
		}

		// Serialize the field as FFieldPath
		TFieldPath<FField> PropertyPath(Value);
		*this << PropertyPath;
		if (IsLoading())
		{
			Value = PropertyPath.Get(Container, ContainerFieldsByName);
			if (!Value && !PropertyPath.IsPathToFieldEmpty())
			{
				// Store the field path for deferred resolving
				UnresolvedProperties.Add(TPair<TFieldPath<FField>, int32>(PropertyPath, BytecodeIndex));
			}
		}
		return *this;
	}

private:
	// used to perform a quick lookup of all the fields in Container. This avoids slow lookups in containers with a massive field count
	TMap<FName, FField*> ContainerFieldsByName;
};