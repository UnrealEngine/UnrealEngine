// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Serialization/PropertyMetadata.h"
#include "Serialization/Archive.h"
#include "Misc/StringBuilder.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"

#if WITH_EDITOR
const ANSICHAR* FPropertyMetadataWriter::PropertyBeginPrefix = "__BEGIN_";
const ANSICHAR* FPropertyMetadataWriter::PropertyEndPrefix = "__END_";
const ANSICHAR* FPropertyMetadataWriter::PropertySuffix = "__";

FPropertyMetadataWriter::FPropertyMetadataWriter(const ANSICHAR* InMessage, FArchive& InAr)
	: Message(InMessage), Ar(InAr), bWritingMetadata(FPropertyMetadata::ShouldWriteMetadata(InAr))
{
	if(bWritingMetadata)
	{
		TAnsiStringBuilder<128> Builder;
		Builder.Appendf("%s%s%s", PropertyBeginPrefix, Message, PropertySuffix);
		Ar.Serialize((void*)Builder.GetData(), Builder.Len());
	}
}

FPropertyMetadataWriter::~FPropertyMetadataWriter()
{
	if (bWritingMetadata)
	{
		TAnsiStringBuilder<128> Builder;
		Builder.Appendf("%s%s%s", PropertyEndPrefix, Message, PropertySuffix);
		Ar.Serialize((void*)Builder.GetData(), Builder.Len());
	}
}
#endif

namespace FPropertyMetadata
{
	bool ShouldWriteMetadata(FArchive& Ar)
	{
#if WITH_EDITOR
		static bool bMetadataRequested = FParse::Param(FCommandLine::Get(), TEXT("WriteMetadata"));
		return bMetadataRequested && Ar.IsCooking() && Ar.IsSaving();
#else
		return false;
#endif
	}
}
