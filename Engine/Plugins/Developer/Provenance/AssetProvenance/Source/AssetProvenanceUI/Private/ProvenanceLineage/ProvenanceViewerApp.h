// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Attribute.h"
#include "ProvenanceLineage/Commands/ProvenanceViewerCommandBinder.h"
#include "ProvenanceLineage/ViewModels/ProvenanceViewerViewModels.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AssetProvenance { class IProvenanceReader; }

namespace UE::AssetProvenanceUI
{
/** Owns the view models and commands of one provenance viewer, for as long as its widget lives. */
class FProvenanceViewerApp : public FNoncopyable
{
public:

	/** @param InReader Read for as long as this lives. A null reader displays as no provenance. */
	explicit FProvenanceViewerApp(const TAttribute<const AssetProvenance::IProvenanceReader*>& InReader);

	const FProvenanceViewerViewModels& GetViewModels() const { return ViewModels; }
	const FProvenanceViewerCommandBinder& GetCommandBinder() const { return CommandBinder; }

private:

	/** Every view model of the viewer. Declared first so the binder can reference it. */
	const FProvenanceViewerViewModels ViewModels;

	/** Binds Back and Forward to the view models above. */
	const FProvenanceViewerCommandBinder CommandBinder;
};
}
