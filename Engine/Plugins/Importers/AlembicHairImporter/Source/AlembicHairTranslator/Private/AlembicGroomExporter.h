// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Exporters/Exporter.h"
#include "AlembicGroomExporter.generated.h"

/**
 * Exporter that writes a UGroomAsset out to an Alembic (.abc) file.
 */
UCLASS()
class UAlembicGroomExporter : public UExporter
{
	GENERATED_BODY()

public:
	UAlembicGroomExporter(const FObjectInitializer& ObjectInitializer);

	//~ Begin UExporter Interface
	virtual bool ExportBinary(UObject* Object, const TCHAR* Type, FArchive& Ar, FFeedbackContext* Warn, int32 FileIndex = 0, uint32 PortFlags = 0) override;
	//~ End UExporter Interface
};
