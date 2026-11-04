// Copyright Epic Games, Inc. All Rights Reserved.

#include "App/UnrealAssetProvenanceApp.h"

namespace UE::AssetProvenanceUI
{
FUnrealAssetProvenanceApp::FUnrealAssetProvenanceApp(AssetProvenance::IUnrealAssetProvenanceManager& InManager)
	: UnstorableSensitiveDataNotifier(InManager)
{
}
}
