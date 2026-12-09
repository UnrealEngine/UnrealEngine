// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "ClassViewerFilter.h"

/** IClassViewerFilter that provides a reason why the class is not allowed. */
class IClassViewerFilterWithReason : public IClassViewerFilter
{
public:
	virtual ~IClassViewerFilterWithReason() = default;

	/**
	 * Alternate version of IsClassAllowed that may also provide a reason why the class is not allowed.
	 *
	 * @param InInitOptions				The Class Viewer/Picker options.
	 * @param InClass					The class to be tested.
	 * @param InFilterFuncs				Useful functions for filtering.
	 * @param OutOptionalFailureReason	Optional reason the class is not allowed.
	 */
	virtual bool IsClassAllowedWithReason(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef< class FClassViewerFilterFuncs > InFilterFuncs, FText* OutOptionalFailureReason = nullptr) = 0;
};
