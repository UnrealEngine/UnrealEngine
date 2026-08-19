// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlayerCore.h"
#include "CodecTypeFormat.h"
#include "StreamTypes.h"

namespace Electra
{

	class IPlayerStreamFilter
	{
	public:
		virtual ~IPlayerStreamFilter() = default;

		virtual bool CanDecode(const FCodecTypeFormat& InCodecType) const = 0;

		virtual bool CanDecodeSubtitle(const FString& MimeType, const FString& Codec) const = 0;
	};



} // namespace Electra


