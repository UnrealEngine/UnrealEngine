// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/OutputDevice.h"

// Output device that writes engine log/diagnostic output to stderr, leaving
// stdout reserved for the structured JSON that UnrealAssetStringify produces.
// Pair this with bAllowEngineStdioOutput=false in the .Target.cs so the engine
// does not also mirror log lines onto stdout.
class FStderrOutput : public FOutputDevice
{
public:
	virtual ~FStderrOutput();
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override;
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, const double Time) override;
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
};
