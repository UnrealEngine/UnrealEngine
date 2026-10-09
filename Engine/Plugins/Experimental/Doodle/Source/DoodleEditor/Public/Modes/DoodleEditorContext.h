// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/StaticClassProvider.h"
#include "DoodleView.h"
#include "HAL/Platform.h"
#include "Templates/Casts.h"
#include "Templates/Models.h"

class FString;
class UClass;
class UObject;

namespace UE::Doodle
{

/** Holds context information for the editor overlay to use */
class IEditorContext
{
public:
	virtual ~IEditorContext() = default;

	/** The object the overlay's drawings are scoped by. Typically, a UWorld. */
	virtual UObject* GetProviderScope() const = 0;

	template<typename T> requires TModels_V<CStaticClassProvider, T>
	T* FindContextObject() const
	{
		return ::Cast<T>(this->FindContextObject(T::StaticClass()));
	}

	/** The first object of the given class this host exposes, or null if it has none */
	UObject* FindContextObject(UClass* InContextObjectClass) const
	{
		return this->OnFindContextObject(InContextObjectClass);
	}

	/** How drawings are sized to the overlay. Queried every frame. */
	virtual ESizeMode GetSizeMode() const = 0;

	/** Non-localized description of where the overlay is hosted (e.g. SLevelViewport). Not meant for display. */
	virtual FString GetDescription() const = 0;

protected:
	virtual UObject* OnFindContextObject(UClass* InContextObjectClass) const = 0;
};

} // UE::Doodle
