// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "uLang/CompilerPasses/ApiLayerInjections.h"

struct FVerseJsonInterfaceGenInjection : uLang::IIntraSemAnalysisInjection
{
	virtual bool Ingest(const uLang::SIntraSemInjectArgs&, const uLang::SProgramContext&, const uLang::SBuildContext&) override;

	// The digests always report errors when compiled on their own, and the JSON is still complete.
	virtual bool RunsWithErrors() const override { return true; }
};
