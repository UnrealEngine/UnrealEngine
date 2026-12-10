// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DatasmithDirectLink.h"

#include "CoreTypes.h"

class FDatasmithFacadeScene;
class FDatasmithFacadeEndpointObserver;

class FDatasmithFacadeDirectLink
{
public:
	DATASMITHFACADE_API FDatasmithFacadeDirectLink();
	DATASMITHFACADE_API ~FDatasmithFacadeDirectLink();

	static DATASMITHFACADE_API bool Init();
	static DATASMITHFACADE_API bool Init(bool bUseDatasmithExporterUI, const TCHAR* RemoteEngineDirPath);
	static DATASMITHFACADE_API int ValidateCommunicationSetup();
	static DATASMITHFACADE_API bool Shutdown();

	DATASMITHFACADE_API bool InitializeForScene(FDatasmithFacadeScene* FacadeScene);
	DATASMITHFACADE_API bool UpdateScene(FDatasmithFacadeScene* FacadeScene);

	/**
	 * Close the initialized DirectLink source if any.
	 */
	DATASMITHFACADE_API void CloseCurrentSource();

	/**
	 * Register an IEndpointObserver that will be notified periodically with the last state of the swarm.
	 * @param Observer      Object that should be notified
	 */
	DATASMITHFACADE_API void AddEndpointObserver(FDatasmithFacadeEndpointObserver* Observer);

	/**
	 * Removes a previously added observer
	 * @param Observer      Observer to remove
	 */
	DATASMITHFACADE_API void RemoveEndpointObserver(FDatasmithFacadeEndpointObserver* Observer);

private:
	FDatasmithDirectLink Impl;
};