// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Datasmith facade.
#include "DatasmithFacadeElement.h"

class FDatasmithFacadeKeyValueProperty;
class FDatasmithFacadeScene;
class IDatasmithMetaDataElement;

class FDatasmithFacadeMetaData : public FDatasmithFacadeElement
{
public:	

	DATASMITHFACADE_API FDatasmithFacadeMetaData(
		const TCHAR* InElementName
	);

	// Add a boolean property to this meta data.
	DATASMITHFACADE_API void AddPropertyBoolean(
		const TCHAR* InPropertyName,
		bool bInPropertyValue
	);

	// Add an sRGBA color property to this meta data.
	DATASMITHFACADE_API void AddPropertyColor(
		const TCHAR*  InPropertyName,
		uint8 InR,
		uint8 InG,
		uint8 InB,
		uint8 InA
	);

	// Add a float property to this meta data.
	DATASMITHFACADE_API void AddPropertyFloat(
		const TCHAR* InPropertyName,
		float InPropertyValue
	);

	// Add a string property to this meta data.
	DATASMITHFACADE_API void AddPropertyString(
		const TCHAR* InPropertyName,
		const TCHAR* InPropertyValue
	);

	// Add a texture property to this meta data.
	DATASMITHFACADE_API void AddPropertyTexture(
		const TCHAR* InPropertyName,
		const TCHAR* InTextureFilePath
	);

	// Add a vector property to this meta data.
	DATASMITHFACADE_API void AddPropertyVector(
		const TCHAR* InPropertyName,
		const TCHAR* InPropertyValue
	);

	DATASMITHFACADE_API void AddProperty(
		const FDatasmithFacadeKeyValueProperty* InProperty
	);

	// Get the total amount of properties in this meta data.
	DATASMITHFACADE_API int32 GetPropertiesCount() const;

	/** Returns a new FDatasmithFacadeKeyValueProperty pointing to the KeyValueProperty at the given index, the returned value must be deleted after used, can be nullptr. */
	DATASMITHFACADE_API FDatasmithFacadeKeyValueProperty* GetNewProperty(
		int32 PropertyIndex
	) const;
	
	/** Sets the Datasmith element that is associated with this meta data */
	DATASMITHFACADE_API void SetAssociatedElement(
		const FDatasmithFacadeElement* Element
	);

	/** Remove the property from this meta data */
	DATASMITHFACADE_API void RemoveProperty(
		const FDatasmithFacadeKeyValueProperty* Property
	);

	/** Remove all properties in this meta data */
	void ResetProperties()
	{
		GetDatasmithMetaDataElement()->ResetProperties();
	}

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API FDatasmithFacadeMetaData(
		const TSharedRef<IDatasmithMetaDataElement>& InMetaDataElement
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithMetaDataElement> GetDatasmithMetaDataElement() const;
};