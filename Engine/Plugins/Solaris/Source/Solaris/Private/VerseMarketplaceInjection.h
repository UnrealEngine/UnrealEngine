// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "CoreMinimal.h" // To define DLLIMPORT/DLLEXPORT before uLang Common is included

#include "uLang/CompilerPasses/ApiLayerInjections.h"

struct AUTORTFM_DISABLE FVerseMarketplaceInjection : uLang::IPostLinkInjection
{
	virtual bool Ingest(const uLang::SProgramContext&, const uLang::SBuildContext&) override;
};
