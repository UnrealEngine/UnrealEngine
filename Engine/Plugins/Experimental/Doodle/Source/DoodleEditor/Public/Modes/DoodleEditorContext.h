// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/StaticClassProvider.h"
#include "DoodleView.h"
#include "HAL/Platform.h"
#include "Math/MathFwd.h"
#include "Misc/Optional.h"
#include "Templates/Casts.h"
#include "Templates/FunctionFwd.h"
#include "Templates/Models.h"

class FString;
class UClass;
class UObject;
struct FImageView;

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

	/** View box the drawings are mapped from, or unset for the canvas default. Queried every frame. */
	virtual TOptional<FDoodleViewBox> GetViewBox() const
	{
		return {};
	}

	/** Returns the rect of the overlay that the drawings are placed in. Return unset to use the whole overlay. This is called every frame. */
	virtual TOptional<FViewRect> GetViewRect() const
	{
		return {};
	}

	/** Returns whether the overlay should let the mouse wheel and the right and middle mouse buttons pass through, to be handled by other widgets */
	virtual bool ShouldPassNavigationInput() const
	{
		return false;
	}

	/** Size of the pixels a capture puts under the drawings (e.g. the viewport). Unset if the host has none, zero if it cannot read them now. */
	virtual TOptional<FIntPoint> GetCaptureSize() const = 0;

	/** Calls the given function with a view of the pixels a capture puts under the drawings, sized as GetCaptureSize, with straight alpha. False if they cannot be read. */
	virtual bool CaptureImage(TFunctionRef<void(FImageView)> InFunc) const = 0;

	/** Non-localized description of where the overlay is hosted (e.g. SLevelViewport). Not meant for display. */
	virtual FString GetDescription() const = 0;

protected:
	virtual UObject* OnFindContextObject(UClass* InContextObjectClass) const = 0;
};

} // UE::Doodle
