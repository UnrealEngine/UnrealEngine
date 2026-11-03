// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IProvenanceC2PAModule.h"
#include "Templates/SharedPointer.h"

namespace UE::ProvenanceC2PA
{
class FProvenanceStandardC2PA;

class FProvenanceC2PAModule : public IProvenanceC2PAModule
{
public:

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	bool IsLibraryLoaded() const { return LibraryHandle != nullptr; }

private:

	void* LibraryHandle = nullptr;

	/** The C2PA API this module exposes to AssetProvenance. Only valid while the module is registered with IAssetProvenanceModule. */
	TSharedPtr<FProvenanceStandardC2PA> ProvenanceStandard;
};
}

