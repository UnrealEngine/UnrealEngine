// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Datasmith facade.
#include "DatasmithFacadeElement.h"


class FDatasmithFacadeMaterialID : 
	public FDatasmithFacadeElement
{
public:
	DATASMITHFACADE_API FDatasmithFacadeMaterialID(
		const TCHAR* MaterialIDName
	);

	virtual ~FDatasmithFacadeMaterialID() {}

	DATASMITHFACADE_API void SetId(
		int32 Id
	);
	
	DATASMITHFACADE_API int32 GetId() const;

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API FDatasmithFacadeMaterialID(
		const TSharedRef<IDatasmithMaterialIDElement>& InMaterialElement
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithMaterialIDElement> GetMaterialIDElement() const;
};