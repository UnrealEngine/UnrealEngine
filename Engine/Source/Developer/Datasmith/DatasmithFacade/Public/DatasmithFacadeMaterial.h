// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Datasmith facade.
#include "DatasmithFacadeElement.h"
#include "DatasmithFacadeTexture.h"

class FDatasmithFacadeKeyValueProperty;

class FDatasmithFacadeBaseMaterial :
	public FDatasmithFacadeElement
{
public:
	enum class EDatasmithMaterialType
	{
		MaterialInstance,
		UEPbrMaterial,
		DecalMaterial,
		Unsupported,
	};

	DATASMITHFACADE_API EDatasmithMaterialType GetDatasmithMaterialType() const;

#ifdef SWIG_FACADE
protected:
#endif
	DATASMITHFACADE_API FDatasmithFacadeBaseMaterial(
		const TSharedRef<IDatasmithBaseMaterialElement>& BaseMaterialElement
	);

	static DATASMITHFACADE_API EDatasmithMaterialType GetDatasmithMaterialType(
		const TSharedRef<IDatasmithBaseMaterialElement>& InMaterial
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithBaseMaterialElement> GetDatasmithBaseMaterial() const;

	static DATASMITHFACADE_API FDatasmithFacadeBaseMaterial* GetNewFacadeBaseMaterialFromSharedPtr(
		const TSharedPtr<IDatasmithBaseMaterialElement>& InMaterial
	);
};

class FDatasmithFacadeMaterialInstance :
	public FDatasmithFacadeBaseMaterial
{
	friend class FDatasmithFacadeScene;

public:

	// Possible Datasmith material types, from EDatasmithMaterialInstanceType in DatasmithDefinitions.h
	enum class EMaterialInstanceType
	{
		Auto,
		Opaque,
		Transparent,
		ClearCoat,
		Custom,
		/** Material has a transparent cutout map */
		CutOut,
		Emissive,
		Decal,
		/** Dummy element to count the number of types */
		Count
	};

	enum class EMaterialInstanceQuality : uint8
	{
		High,
		Low,
		/** Dummy element to count the number of qualities */
		Count
	};

public:

	DATASMITHFACADE_API FDatasmithFacadeMaterialInstance(
		const TCHAR* InElementName
	);

	virtual ~FDatasmithFacadeMaterialInstance() {}

	DATASMITHFACADE_API EMaterialInstanceType GetMaterialType() const;

	DATASMITHFACADE_API void SetMaterialType(
		EMaterialInstanceType InMaterialInstanceType
	);

	DATASMITHFACADE_API EMaterialInstanceQuality GetQuality() const;

	DATASMITHFACADE_API void SetQuality(
		EMaterialInstanceQuality InQuality
	);

	/** Get the material path name used when material type is set to Custom */
	DATASMITHFACADE_API const TCHAR* GetCustomMaterialPathName() const;

	/** Set the material path name used when material type is set to Custom */
	DATASMITHFACADE_API void SetCustomMaterialPathName(
		const TCHAR* InPathName
	);

	// Add a Datasmith material sRGBA color property.
	DATASMITHFACADE_API void AddColor(
		const TCHAR*  InPropertyName, // color property name
		unsigned char InR,            // red
		unsigned char InG,            // green
		unsigned char InB,            // blue
		unsigned char InA             // alpha
	);

	// Add a Datasmith material linear color property.
	DATASMITHFACADE_API void AddColor(
		const TCHAR* InPropertyName, // color property name
		float        InR,            // red
		float        InG,            // green
		float        InB,            // blue
		float        InA             // alpha
	);

	// Add a Datasmith material texture property.
	DATASMITHFACADE_API void AddTexture(
		const TCHAR* InPropertyName,             // texture property name
		const FDatasmithFacadeTexture* InTexture // texture file path
	);

	// Add a Datasmith material string property.
	DATASMITHFACADE_API void AddString(
		const TCHAR* InPropertyName, // property name
		const TCHAR* InPropertyValue // property value
	);

	// Add a Datasmith material float property.
	DATASMITHFACADE_API void AddFloat(
		const TCHAR* InPropertyName, // property name
		float        InPropertyValue // property value
	);

	// Add a Datasmith material boolean property.
	DATASMITHFACADE_API void AddBoolean(
		const TCHAR* InPropertyName,  // property name
		bool         bInPropertyValue // property value
	);

	DATASMITHFACADE_API int32 GetPropertiesCount() const;

	/** Returns a new FDatasmithFacadeKeyValueProperty pointing to the KeyValueProperty at the given index, the returned value must be deleted after used, can be nullptr. */
	DATASMITHFACADE_API FDatasmithFacadeKeyValueProperty* GetNewProperty(
		int32 PropertyIndex
	) const;

	/** Returns a new FDatasmithFacadeKeyValueProperty pointing to the KeyValueProperty with the given name, the returned value must be deleted after used, can be nullptr. */
	DATASMITHFACADE_API FDatasmithFacadeKeyValueProperty* GetNewPropertyByName(
		const TCHAR* PropertyName
	) const;

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API FDatasmithFacadeMaterialInstance(
		const TSharedRef<IDatasmithMaterialInstanceElement>& InMaterialRef
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithMaterialInstanceElement> GetDatasmithMaterialInstance() const;
};
