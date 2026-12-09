// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/ProvenanceViewerApp.h"

namespace UE::AssetProvenanceUI
{
FProvenanceViewerApp::FProvenanceViewerApp(const TAttribute<const AssetProvenance::IProvenanceReader*>& InReader)
	: ViewModels(InReader)
	, CommandBinder(ViewModels)
{
}
}
