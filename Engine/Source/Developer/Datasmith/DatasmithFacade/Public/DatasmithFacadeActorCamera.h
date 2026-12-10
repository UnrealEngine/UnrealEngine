// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Datasmith facade.
#include "DatasmithFacadeActor.h"


class FDatasmithFacadeActorCamera :
	public FDatasmithFacadeActor
{
public:

	DATASMITHFACADE_API FDatasmithFacadeActorCamera(
		const TCHAR* InElementName
	);

	virtual ~FDatasmithFacadeActorCamera() {}

	// Set the world position of the Datasmith camera actor.
	DATASMITHFACADE_API void SetCameraPosition(
		double InX, // camera position on the X axis
		double InY, // camera position on the Y axis
		double InZ  // camera position on the Z axis
	);

	// Set the world rotation of the Datasmith camera actor with the camera world forward and up directions.
	DATASMITHFACADE_API void SetCameraRotation(
		double InForwardX, // camera forward direction on the X axis
		double InForwardY, // camera forward direction on the Y axis
		double InForwardZ, // camera forward direction on the Z axis
		double InUpX,      // camera up direction on the X axis
		double InUpY,      // camera up direction on the Y axis
		double InUpZ       // camera up direction on the Z axis
	);

	// Set the sensor width of the Datasmith camera.
	DATASMITHFACADE_API void SetSensorWidth(
		float InSensorWidth // camera sensor width (in millimeters)
	);

	/** Get camera sensor width */
	DATASMITHFACADE_API float GetSensorWidth() const;
	
	// Set the aspect ratio of the Datasmith camera.
	DATASMITHFACADE_API void SetAspectRatio(
		float InAspectRatio // camera aspect ratio (width/height)
	);

	/** Get Datasmith camera aspect ratio (width/height) */
	DATASMITHFACADE_API float GetAspectRatio() const;

	// Set the Datasmith camera focus distance with the current camera world position and a target world position.
	DATASMITHFACADE_API void SetFocusDistance(
		float InTargetX, // target position on the X axis
		float InTargetY, // target position on the Y axis
		float InTargetZ  // target position on the Z axis
	);

	// Set the Datasmith camera focus distance.
	DATASMITHFACADE_API void SetFocusDistance(
		float InFocusDistance // camera focus distance (in world units)
	);

	/** Get camera focus distance */
	DATASMITHFACADE_API float GetFocusDistance() const;
	
	// Set the Datasmith camera focal length.
	DATASMITHFACADE_API void SetFocalLength(
		float InFocalLength // camera focal length (in millimeters)
	);

	// Set the Datasmith camera focal length.
	DATASMITHFACADE_API void SetFocalLength(
		float InFOV,         // camera field of view (in degrees)
		bool  bInVerticalFOV // whether or not the field of view value represents the camera view height
	);

	/** Get camera focal length in millimeters */
	DATASMITHFACADE_API float GetFocalLength() const;

	// Set the Datasmith camera look-at actor.
	DATASMITHFACADE_API void SetLookAtActor(
		const TCHAR* InActorName // look-at actor name
	);

	// Get the Datasmith camera look-at actor.
	DATASMITHFACADE_API const TCHAR* GetLookAtActor() const;

	// Set the Datasmith camera look-at roll allowed state.
	DATASMITHFACADE_API void SetLookAtAllowRoll(
		bool bInAllow // allow roll when look-at is active
	);

	// Get the Datasmith camera look-at roll allowed state.
	DATASMITHFACADE_API bool GetLookAtAllowRoll() const;

	/** The focus method of the camera, either None (no DoF) or Manual */
	DATASMITHFACADE_API bool GetEnableDepthOfField() const;

	/** The focus method of the camera, either None (no DoF) or Manual */
	DATASMITHFACADE_API void SetEnableDepthOfField(
		bool bInEnableDepthOfField
	);

	/** Get camera FStop also known as FNumber */
	DATASMITHFACADE_API float GetFStop() const;

	/** Set camera FStop also known as FNumber */
	DATASMITHFACADE_API void SetFStop(
		float InFStop
	);

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API FDatasmithFacadeActorCamera(
		const TSharedRef<IDatasmithCameraActorElement>& InInternalElement
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithCameraActorElement> GetDatasmithActorCameraElement() const;
};
