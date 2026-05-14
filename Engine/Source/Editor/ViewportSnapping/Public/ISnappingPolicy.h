// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FPrimitiveDrawInterface;
class FSceneView;

class ISnappingPolicy
{
public:
	virtual ~ISnappingPolicy() = default;

	/**
	 * Snaps a scale value to the scale grid
	 *
	 * @param Point	The point to snap.  This value will be modified to account for snapping
	 * @param GridBase	Base grid offset
	 */
	virtual void SnapScale(FVector& Point, const FVector& GridBase)=0;

	/**
	 * Snaps a point value to the positional grid
	 *
	 * @param Point	The point to snap.  This value will be modified to account for snapping
	 * @param GridBase	Base grid offset
	 */
	virtual void SnapPointToGrid(FVector& Point, const FVector& GridBase)=0;

	/**
	 * Snaps a rotator to the rotational grid
	 *
	 * @param Rotation	The rotator to snap.  This value will be modified to account for snapping
	 */
	virtual void SnapRotatorToGrid(FRotator& Rotation)=0;

	/**
	 * Clears all vertices being drawn to help a user snap
	 *
	 * @param bClearImmediatley	true to clear helpers without fading them out
	 */
	virtual void ClearSnappingHelpers(bool bClearImmediately = false)=0;

	/**
	 * Draws snapping helpers 
	 *
	 * @param View	The current view of the scene
	 * @param PDI	Drawing interface
	 */
	virtual void DrawSnappingHelpers(const FSceneView* View, FPrimitiveDrawInterface* PDI)=0;

	/**
	 * @return true if rotation snapping is enabled
	 */
	virtual bool IsRotationSnappingEnabled() const = 0;

	/**
	 * @return true if translation snapping is enabled
	 */
	virtual bool IsTranslationSnappingEnabled() const = 0;

	/**
	 * @return true if scale snapping is enabled
	 */
	virtual bool IsScaleSnappingEnabled() const = 0;

	/**
	 * Get the names of all snap types owned by this policy.
	 *
	 * @return Array of snap type names
	 */
	virtual TArray<FName> GetSnapTypeNames() const = 0;

	/**
	 * @return true if the specified snap type is enabled
	 */
	virtual bool IsSnapTypeEnabled(FName InSnapTypeName) const = 0;

	/**
	 * Sets the enabled state of the specified snap type.
	 * Unrecognized type names are ignored.
	 *
	 * @param InSnapTypeName    The snap type to modify
	 * @param bEnabled          The desired enabled state
	 */
	virtual void SetSnapTypeEnabled(FName InSnapTypeName, bool bEnabled) = 0;

	/**
	 * @return true if any snap type owned by this policy is enabled.
	 */
	virtual bool IsAnySnapTypeEnabled() const
	{
		for (const FName& Name : GetSnapTypeNames())
		{
			if (IsSnapTypeEnabled(Name))
			{
				return true;
			}
		}
		return false;
	}
};
