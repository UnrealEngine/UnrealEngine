// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Datasmith facade.
#include "DatasmithFacadeActor.h"
#include "DatasmithFacadeMaterial.h"

class FDatasmithFacadeActorDecal : public FDatasmithFacadeActor
{
	friend class FDatasmithFacadeScene;

public:
	DATASMITHFACADE_API FDatasmithFacadeActorDecal(
		const TCHAR* InElementName // Datasmith element name
	);

	virtual ~FDatasmithFacadeActorDecal() {}

	/** Get the Decal element size */
	DATASMITHFACADE_API void GetDimensions(double& OutX, double& OutY, double& OutZ) const;

	/** Set the Decal element size */
	DATASMITHFACADE_API void SetDimensions(double InX, double InY, double InZ);

	/** Get the path name of the Material associated with the actor */
	DATASMITHFACADE_API const TCHAR* GetDecalMaterialPathName() const;

	/** Set the path name of the Material that the Decal actor uses */
	DATASMITHFACADE_API void SetDecalMaterialPathName(const TCHAR*);

	/** Get the order in which Decal element is rendered */
	DATASMITHFACADE_API int32 GetSortOrder() const;

	/** Set the order in which decal elements are rendered.  Higher values draw later (on top) */
	DATASMITHFACADE_API void SetSortOrder(int32);

#ifdef SWIG_FACADE
protected:
#endif
	DATASMITHFACADE_API FDatasmithFacadeActorDecal(
		const TSharedRef<IDatasmithDecalActorElement>& InInternalActor
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithDecalActorElement> GetDatasmithDecalActorElement() const;
};

class FDatasmithFacadeDecalMaterial : public FDatasmithFacadeBaseMaterial
{
	friend class FDatasmithFacadeScene;

public:

	DATASMITHFACADE_API FDatasmithFacadeDecalMaterial(
		const TCHAR* InElementName // Datasmith element name
	);

	virtual ~FDatasmithFacadeDecalMaterial() {}

	/** Get path name of the diffuse texture associated with the material */
	DATASMITHFACADE_API const TCHAR* GetDiffuseTexturePathName() const;

	/** Set path name of the diffuse texture associated with the material */
	DATASMITHFACADE_API void SetDiffuseTexturePathName(const TCHAR* DiffuseTexturePathName);

	/** Get path name of the normal texture associated with the material */
	DATASMITHFACADE_API const TCHAR* GetNormalTexturePathName() const;

	/** Set path name of the normal texture associated with the material */
	DATASMITHFACADE_API void SetNormalTexturePathName(const TCHAR* NormalTexturePathName);

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API FDatasmithFacadeDecalMaterial(
		const TSharedRef<IDatasmithDecalMaterialElement>& InMaterialRef
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithDecalMaterialElement> GetDatasmithDecalMaterial() const;
};
