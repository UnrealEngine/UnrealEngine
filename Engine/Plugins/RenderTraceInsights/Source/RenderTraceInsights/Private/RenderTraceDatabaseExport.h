// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace TraceServices { class IAnalysisSession; }

namespace UE
{
namespace RenderTraceInsights
{

// Writes the material uniform buffer history recorded by the MaterialCache render trace channel to an SQLite database, replacing
// the file if it exists. bSymbolsResolved is recorded in the database, so readers know whether pending symbols are expected.
bool ExportMaterialCacheTrace(const TraceServices::IAnalysisSession& Session, const FString& Filename, bool bSymbolsResolved, FString& OutError);

} //namespace RenderTraceInsights
} //namespace UE
