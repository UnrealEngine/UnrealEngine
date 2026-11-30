// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Stylization/StylizationTypes.h"

/**
 * Module-internal helpers of the stylization render graphs; not exported.
 */
namespace UE::TextureSynthesis::Stylization
{
/** Uploads one float per texel. Values must stay alive until the graph has executed; the upload does not copy. */
FRDGScalarImage UploadScalarImage(FRDGBuilder& GraphBuilder, TConstArrayView<float> Values, FIntPoint Size, const TCHAR* Name);

FRDGImage CreateImage(FRDGBuilder& GraphBuilder, FIntPoint Size, EImageValues Values, const TCHAR* Name);

/** Group count for one thread per texel. */
FIntVector TexelGroupCount(FIntPoint Size);
}
