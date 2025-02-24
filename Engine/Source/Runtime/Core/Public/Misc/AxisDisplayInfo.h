// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeature.h"
#include "Internationalization/Text.h"
#include "Math/Axis.h"
#include "Math/Color.h"

namespace AxisDisplayInfo
{
	/**
	 * Gets the axis display coordinate system to use.
	 *
	 * The return value may be driven by the config system and therefore
	 * it should not be cached until the editor has finished loading.
	 *
	 * @return The display coordinate system, either EAxisList::XYZ or EAxisList::LeftUpForward
	 */
	CORE_API EAxisList::Type GetAxisDisplayCoordinateSystem();

	/**
	 * Gets the display name to use for the given axis.
	 * 
	 * The return value may be driven by the config system and therefore
	 * it should not be cached until the editor has finished loading.
	 *
	 * @param Axis The axis whose display name you are requesting
	 * @return The display name corresponding to the given axis
	 */
	CORE_API FText GetAxisDisplayName(EAxisList::Type Axis);

	/**
	 * Gets the short display name to use for the given axis.
	 * 
	 * The return value may be driven by the config system and therefore
	 * it should not be cached until the editor has finished loading.
	 *
	 * @param Axis The axis whose short display name you are requesting
	 * @return The short display name corresponding to the given axis
	 */
	CORE_API FText GetAxisDisplayNameShort(EAxisList::Type Axis);

	/**
	 * Gets the color to use for the given axis.
	 * 
	 * The return value may be driven by the config system and therefore
	 * it should not be cached until the editor has finished loading.
	 * 
	 * @param Axis The axis whose color you are requesting
	 * @return The color corresponding to the given axis
	 */
	CORE_API FLinearColor GetAxisColor(EAxisList::Type Axis);

	/**
	 * Gets whether or not the engine uses forward/right/up nomenclature for display names.
	 * 
	 * The return value may be driven by the config system and therefore
	 * it should not be cached until the editor has finished loading.
	 */
	CORE_API bool UseForwardRightUpDisplayNames();
};

class IAxisDisplayInfo : public IModularFeature
{
public:
	virtual ~IAxisDisplayInfo() = default;

	static FName GetModularFeatureName()
	{
		static const FName Name = TEXT("AxisDisplayInfo");
		return Name;
	}

	/**
	 * Gets the axis display coordinate system to use.
	 *
	 * The return value may be driven by the config system and therefore
	 * it should not be cached until the editor has finished loading.
	 *
	 * @return The display coordinate system, either EAxisList::XYZ or EAxisList::LeftUpForward
	 */
	virtual EAxisList::Type GetAxisDisplayCoordinateSystem() = 0;

	/**
	 * Gets the display name to use for the given axis.
	 *
	 * @param Axis The axis whose display name you are requesting
	 * @return The display name corresponding to the given axis
	 */
	virtual FText GetAxisDisplayName(EAxisList::Type Axis) = 0;

	/**
	 * Gets the short display name to use for the given axis.
	 *
	 * @param Axis The axis whose short display name you are requesting
	 * @return The short display name corresponding to the given axis
	 */
	virtual FText GetAxisDisplayNameShort(EAxisList::Type Axis) = 0;

	/**
	 * Gets the color to use for the given axis.
	 *
	 * @param Axis The axis whose color you are requesting
	 * @return The color corresponding to the given axis
	 */
	virtual FLinearColor GetAxisColor(EAxisList::Type Axis) = 0;

	/**
	 * Gets whether or not the engine uses forward/right/up nomenclature for display names.
	 */
	virtual bool UseForwardRightUpDisplayNames() = 0;
};
