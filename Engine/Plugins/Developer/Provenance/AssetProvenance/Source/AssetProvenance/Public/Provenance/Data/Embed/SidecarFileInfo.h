// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::AssetProvenance
{
/** What a standard recommends naming and labelling its sidecar files. */
struct FSidecarFileInfo
{
	/** Without the leading dot, e.g. "c2pa". */
	FString FileExtension;

	/** e.g. "application/c2pa". */
	FString MimeType;
};
}
