// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

class UClass;
class UObject;

namespace UE::Doodle
{

/** Holds context information for the editor canvas to use */
class IEditorCanvasContext
{
public:
	virtual ~IEditorCanvasContext() = default;

	/** The object the canvas's drawings are scoped by. Typically, a UWorld. */
	virtual UObject* GetProviderScope() const = 0;

	/** The first object of the given class this host exposes, or null if it has none */
	virtual UObject* FindContextObject(UClass* InContextObjectClass) const = 0;
};

} // UE::Doodle
