// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

struct FAssetData;

namespace UE::AssetProvenanceUI::ProvenanceViewerWindow
{
/**
 * Loads InAsset, finds its provenance and opens a non-modal viewer window, or explains in a dialog why it cannot. Only
 * reads: it opens no edit and saves nothing, though finding the provenance records the asset's path if it has moved.
 */
void Open(const FAssetData& InAsset);
}
