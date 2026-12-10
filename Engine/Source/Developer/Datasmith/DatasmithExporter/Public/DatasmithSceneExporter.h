// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "DatasmithTypes.h"
#include "DatasmithUtils.h"
#include "IDatasmithSceneElements.h"
#include "Math/Color.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class FDatasmithLogger;
class FDatasmithSceneExporterImpl;
class IDatasmithProgressManager;
class IDatasmithScene;

/**
 * This is the export for a DatasmithScene. Call PreExport, then Export to finish the export process.
 */
class FDatasmithSceneExporter
{
public:
	DATASMITHEXPORTER_API FDatasmithSceneExporter();
	DATASMITHEXPORTER_API ~FDatasmithSceneExporter();

	/**
	 * Indicates that we're starting the export process. Starts the export metrics.
	 */
	DATASMITHEXPORTER_API void PreExport();

	/**
	 * Exports the entire scene.
	 * It will create the scene file as well as the resized textures (in case of resize is enabled).
	 *
	 * @param bCleanupUnusedElements Remove unused meshes, textures and materials before exporting
	 */
	DATASMITHEXPORTER_API void Export( TSharedRef< IDatasmithScene > DatasmithScene, bool bCleanupUnusedElements = true );

	/** Resets all the settings on the scene */
	UE_DEPRECATED(5.1, "This function was selectively reseting the export state and was preserving the export paths. We should now directly set the fields we want to change instead.")
	DATASMITHEXPORTER_API void Reset();

	/** Sets the progress manager for visual feedback on exporting */
	DATASMITHEXPORTER_API void SetProgressManager( const TSharedPtr< IDatasmithProgressManager >& InProgressManager );

	/** Sets the logger to store the summary of the export process */
	DATASMITHEXPORTER_API void SetLogger( const TSharedPtr< FDatasmithLogger >& InLogger );

	/** Sets the name of the scene to export. The resulting file and folder will use this name. */
    DATASMITHEXPORTER_API void SetName(const TCHAR* InName);

	/** Gets the name of the scene to export. */
	DATASMITHEXPORTER_API const TCHAR* GetName() const;

	/**
	 * Sets the output path to where this scene will be exported.
	 */
	DATASMITHEXPORTER_API void SetOutputPath(const TCHAR* InOutputPath);
	DATASMITHEXPORTER_API const TCHAR* GetOutputPath() const;

	/**
	 * Gets the path to the assets output folder. This is where we output the mesh files, textures, etc.
	 */
	DATASMITHEXPORTER_API const TCHAR* GetAssetsOutputPath() const;

private:
	TUniquePtr< FDatasmithSceneExporterImpl > Impl;
};
