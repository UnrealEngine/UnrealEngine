// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "JsonDomBuilder.h"
#include "Provenance/Data/Options/EProvenanceSaveFlags.h"

class UObject;

/**
 * Gives the assets an Unreal Canvas tool makes the provenance of the file they came from.
 *
 * The app signs a detached C2PA manifest for the file it sends and passes its path as the tool's ProvenancePath
 * argument. Most of the ways a tool makes assets never reach AssetProvenance's import listener, which reads only a
 * manifest embedded in the file it imports: promotion copies cached assets, a cutout is built from decoded pixels, a
 * skybox imports re-encoded images, and a mesh or splat cannot embed one. So each tool hands its assets over here.
 */
namespace UE::UnrealCanvasBridge::Provenance
{
	/** The schema of a tool's ProvenancePath argument: the manifest of the content its ContentArgument names or carries. */
	FJsonDomBuilder::FObject MakeProvenancePathProperty(const TCHAR* ContentArgument);

	/**
	 * Attaches the provenance in ManifestFile to each of Assets, replacing any they carry.
	 *
	 * @param ManifestFile The tool's ProvenancePath argument. Empty attaches nothing.
	 * @param ContentFile The file the app sent, which the manifest binds. A manifest that does not bind it attaches nothing.
	 * @param Assets What the tool made from ContentFile. An object that cannot hold asset user data (a splat) is skipped.
	 * @param Flags Whether the packages of the assets are saved, or only marked dirty for the tool's own save.
	 * @return How many of Assets now carry the provenance.
	 */
	int32 AttachFromManifest(
		const FString& ManifestFile,
		const FString& ContentFile,
		TConstArrayView<UObject*> Assets,
		UE::AssetProvenance::EProvenanceSaveFlags Flags = UE::AssetProvenance::EProvenanceSaveFlags::None
		);

	/** The same, for content the app sent as bytes rather than as a file. Format is their file extension. */
	int32 AttachFromManifest(
		const FString& ManifestFile,
		TConstArrayView<uint8> ContentBytes,
		FStringView Format,
		TConstArrayView<UObject*> Assets,
		UE::AssetProvenance::EProvenanceSaveFlags Flags = UE::AssetProvenance::EProvenanceSaveFlags::None
		);
}
