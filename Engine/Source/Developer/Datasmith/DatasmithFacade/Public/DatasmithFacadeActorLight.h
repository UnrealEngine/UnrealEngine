// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Datasmith facade.
#include "DatasmithFacadeActor.h"
#include "DatasmithFacadeMaterialID.h"

class IDatasmithLightActorElement;
class IDatasmithPointLightElement;

class FDatasmithFacadeActorLight : public FDatasmithFacadeActor
{
public:
	virtual ~FDatasmithFacadeActorLight() {}

	/** Return true on light enabled, false otherwise */
	DATASMITHFACADE_API bool IsEnabled() const;

	/** Set enable property of the light */
	DATASMITHFACADE_API void SetEnabled(
		bool bIsEnabled
	);

	/** Get light intensity */
	DATASMITHFACADE_API double GetIntensity() const;

	/** Set light intensity */
	DATASMITHFACADE_API void SetIntensity(
		double Intensity
	);

	/** Get light color in sRGB mode */
	DATASMITHFACADE_API void GetColor(
		uint8& OutR,
		uint8& OutG,
		uint8& OutB,
		uint8& OutA
	) const;

	/** Get light color on linear mode */
	DATASMITHFACADE_API void GetColor(
		float& OutR,
		float& OutG,
		float& OutB,
		float& OutA
	) const;

	/** Set the Datasmith light sRGBA color. */
	DATASMITHFACADE_API void SetColor(
		uint8 InR,
		uint8 InG,
		uint8 InB,
		uint8 InA
	);

	/** Set the Datasmith light linear color. */
	DATASMITHFACADE_API void SetColor(
		float InR,
		float InG,
		float InB,
		float InA
	);

	/** Get the light temperature in Kelvin */
	DATASMITHFACADE_API double GetTemperature() const;

	/** Set the light temperature in Kelvin */
	DATASMITHFACADE_API void SetTemperature(
		double Temperature
	);

	/** Get if the light color is controlled by temperature */
	DATASMITHFACADE_API bool GetUseTemperature() const;

	/** Set if the light color is controlled by temperature */
	DATASMITHFACADE_API void SetUseTemperature(
		bool bUseTemperature
	);

	/** Get the path of the Ies definition file */
	DATASMITHFACADE_API const TCHAR* GetIesFile() const;

	DATASMITHFACADE_API void WriteIESFile(
		const TCHAR* InIESFileFolder,
		const TCHAR* InIESFileName,
		const TCHAR* InIESData
	);

	/** Set the path of the Ies definition file */
	DATASMITHFACADE_API void SetIesFile(
		const TCHAR* IesFile
	);

	/** Get if this light is controlled by Ies definition file */
	DATASMITHFACADE_API bool GetUseIes() const;

	/** Set if this light is controlled by Ies definition file */
	DATASMITHFACADE_API void SetUseIes(
		bool bUseIes
	);

	/** Get the Ies brightness multiplier */
	DATASMITHFACADE_API double GetIesBrightnessScale() const;

	/** Set the Ies brightness multiplier */
	DATASMITHFACADE_API void SetIesBrightnessScale(
		double IesBrightnessScale
	);

	/** Get if the emissive amount of the ies is controlled by the brightness scale */
	DATASMITHFACADE_API bool GetUseIesBrightness() const;

	/** Set if the emissive amount of the ies is controlled by the brightness scale */
	DATASMITHFACADE_API void SetUseIesBrightness(
		bool bUseIesBrightness
	);

	/** Get the rotation applied to the IES shape in the form of quaternion members */
	DATASMITHFACADE_API void GetIesRotation(
		float& OutX,
		float& OutY,
		float& OutZ,
		float& OutW
	) const;

	/** Get the rotation applied to the IES shape in the form of euler angles */
	DATASMITHFACADE_API void GetIesRotation(
		float& OutPitch,
		float& OutYaw,
		float& OutRoll
	) const;

	/** Set the rotation to apply to the IES shape in Quaternion format */
	DATASMITHFACADE_API void SetIesRotation(
		float X,
		float Y,
		float Z,
		float W
	);

	/** Set the rotation to apply to the IES shape from euler angles */
	DATASMITHFACADE_API void SetIesRotation(
		float Pitch,
		float Yaw,
		float Roll
	);

	/**
	 *	Returns a new FDatasmithFacadeMaterialID pointing to the light function material on this light
	 *	If no light function material is set on this light, returned value is nullptr.
	 *	The caller is responsible of deleting the returned object pointer.
	 **/
	DATASMITHFACADE_API FDatasmithFacadeMaterialID* GetNewLightFunctionMaterial();

	/** Set the light function material on this light */
	DATASMITHFACADE_API void SetLightFunctionMaterial(
		FDatasmithFacadeMaterialID& InMaterial
	);

	/** Set the light function material on this light */
	DATASMITHFACADE_API void SetLightFunctionMaterial(
		const TCHAR* InMaterialName
	);

#ifdef SWIG_FACADE
protected:
#endif
	DATASMITHFACADE_API FDatasmithFacadeActorLight(
		const TSharedRef<IDatasmithLightActorElement>& InInternalActor
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithLightActorElement> GetDatasmithLightActorElement() const;
};

class FDatasmithFacadePointLight : public FDatasmithFacadeActorLight
{
public:
	// Possible Datasmith point light intensity units.
	// Copy of EDatasmithLightUnits from DatasmithCore DatasmithDefinitions.h.
	enum class EPointLightIntensityUnit
	{
		Unitless,
		Candelas,
		Lumens
	};

	DATASMITHFACADE_API FDatasmithFacadePointLight(
		const TCHAR* InElementName
	);

	virtual ~FDatasmithFacadePointLight() {}

	DATASMITHFACADE_API void SetIntensityUnits(
		EPointLightIntensityUnit InUnits
	);
	
	DATASMITHFACADE_API EPointLightIntensityUnit GetIntensityUnits() const;

	/** Get light radius, width in case of 2D light sources */
	DATASMITHFACADE_API float GetSourceRadius() const;

	/** Set light radius, width in case of 2D light sources */
	DATASMITHFACADE_API void SetSourceRadius(
		float SourceRadius
	);

	/** Get light length only affects 2D shaped lights */
	DATASMITHFACADE_API float GetSourceLength() const;

	/** Set light length only affects 2D shaped lights */
	DATASMITHFACADE_API void SetSourceLength(
		float SourceLength
	);

	/** Get attenuation radius in centimeters */
	DATASMITHFACADE_API float GetAttenuationRadius() const;

	/** Set attenuation radius in centimeters */
	DATASMITHFACADE_API void SetAttenuationRadius(
		float AttenuationRadius
	);

#ifdef SWIG_FACADE
protected:
#endif
	DATASMITHFACADE_API FDatasmithFacadePointLight(
		const TSharedRef<IDatasmithPointLightElement>& InInternalActor
	);

private:

	TSharedRef<IDatasmithPointLightElement> GetDatasmithPointLightElement() const;
};

class FDatasmithFacadeSpotLight: public FDatasmithFacadePointLight
{
public:
	DATASMITHFACADE_API FDatasmithFacadeSpotLight(
		const TCHAR* InElementName
	);

	virtual ~FDatasmithFacadeSpotLight() {}

	/** Get the inner cone angle for spot lights in degrees */
	DATASMITHFACADE_API float GetInnerConeAngle() const;

	/** Set the inner cone angle for spot lights in degrees */
	DATASMITHFACADE_API void SetInnerConeAngle(
		float InnerConeAngle
	);

	/** Get the outer cone angle for spot lights in degrees */
	DATASMITHFACADE_API float GetOuterConeAngle() const;

	/** Set the outer cone angle for spot lights in degrees */
	DATASMITHFACADE_API void SetOuterConeAngle(
		float OuterConeAngle
	);

#ifdef SWIG_FACADE
protected:
#endif
	DATASMITHFACADE_API FDatasmithFacadeSpotLight(
		const TSharedRef<IDatasmithSpotLightElement>& InInternalActor
	);

private:

	TSharedRef<IDatasmithSpotLightElement> GetDatasmithSpotLightElement() const;
};

class FDatasmithFacadeDirectionalLight : public FDatasmithFacadeActorLight
{
public:
	DATASMITHFACADE_API FDatasmithFacadeDirectionalLight(
		const TCHAR* InElementName
	);

	virtual ~FDatasmithFacadeDirectionalLight() {}

#ifdef SWIG_FACADE
protected:
#endif
	DATASMITHFACADE_API FDatasmithFacadeDirectionalLight(
		const TSharedRef<IDatasmithDirectionalLightElement>& InInternalActor
	);
};

/**
 * An area light is an emissive shape (light shape) with a light component (light type)
 */
class FDatasmithFacadeAreaLight : public FDatasmithFacadeSpotLight
{
public:
	DATASMITHFACADE_API FDatasmithFacadeAreaLight(
		const TCHAR* InElementName
	);

	virtual ~FDatasmithFacadeAreaLight() {}

	// Possible Datasmith area light shapes.
	// Copy of EDatasmithLightShape from DatasmithCore DatasmithDefinitions.h.
	enum class EAreaLightShape : uint8
	{
		Rectangle,
		Disc,
		Sphere,
		Cylinder,
		None
	};

	// Possible Datasmith area light types.
	// Copy of EDatasmithAreaLightType from DatasmithCore DatasmithDefinitions.h.
	enum class EAreaLightType
	{
		Point,
		Spot,
		IES_DEPRECATED,
		Rect
	};

	/** Get the light shape Rectangle/Sphere/Disc/Cylinder */
	DATASMITHFACADE_API EAreaLightShape GetLightShape() const;

	/** Set the light shape Rectangle/Sphere/Disc/Cylinder */
	DATASMITHFACADE_API void SetLightShape(
		EAreaLightShape Shape
	);

	/** Set the type of light for an area light: Point/Spot/Rect */
	DATASMITHFACADE_API void SetLightType(
		EAreaLightType LightType
	);
	
	DATASMITHFACADE_API EAreaLightType GetLightType() const;

	/** Set the area light shape size on the Y axis */
	DATASMITHFACADE_API void SetWidth(
		float InWidth
	);
	
	DATASMITHFACADE_API float GetWidth() const;

	/** Set the area light shape size on the X axis */
	DATASMITHFACADE_API void SetLength(
		float InLength
	);
	
	DATASMITHFACADE_API float GetLength() const;

#ifdef SWIG_FACADE
protected:
#endif
	DATASMITHFACADE_API FDatasmithFacadeAreaLight(
		const TSharedRef<IDatasmithAreaLightElement>& InInternalActor
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithAreaLightElement> GetDatasmithAreaLightElement() const;
};

/**
 * Represents a ALightmassPortal
 *
 * Use the actor scale to drive the portal dimensions
 */
class FDatasmithFacadeLightmassPortal : public FDatasmithFacadePointLight
{
public:
	DATASMITHFACADE_API FDatasmithFacadeLightmassPortal(
		const TCHAR* InElementName
	);

	virtual ~FDatasmithFacadeLightmassPortal() {}

#ifdef SWIG_FACADE
protected:
#endif
	DATASMITHFACADE_API FDatasmithFacadeLightmassPortal(
		const TSharedRef<IDatasmithLightmassPortalElement>& InInternalActor
	);
};