// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"

namespace Electra
{
	/**
	 * A key-value element used for HTTP request and response headers.
	 */
	struct FMediaHTTPHeader
	{
		FString Header;
		FString Value;

		FMediaHTTPHeader() = default;
		FMediaHTTPHeader(const FString& InHeader, const FString& InValue)
			: Header(InHeader), Value(InValue)
		{ }
		FMediaHTTPHeader(FString&& InHeader, FString&& InValue)
			: Header(MoveTemp(InHeader)), Value(MoveTemp(InValue))
		{ }

		bool IsSet() const
		{
			return !Header.IsEmpty() && !Value.IsEmpty();
		}
		void Empty()
		{
			Header.Empty();
			Value.Empty();
		}
	};

	/**
	 * This struct describes a URL used in media streaming.
	 */
	struct FMediaURL
	{
		/**
		 * The URL itself
		 */
		FString URL;

		/**
		 * The "CDN" this URL is hosted on, if known
		 *
		 * DASH: @serviceLocation attribute
		 * HLS: PATHWAY-ID attribute
		 * other: not used
		 */
		FString CDN;

		/**
		 * Any request headers that may be required to be sent along with the request.
		 */
		TArray<FMediaHTTPHeader> Headers;

		/**
		 * A magic value uniquely identifying the AdaptationSet for header caching.
		 */
		uint64 AdaptationSetCacheTag = 0;

		/**
		 * DVB DASH prioritization attributes.
		 */
		int32 DVBweight = 1;
		int32 DVBpriority = 1;

		void Empty()
		{
			URL.Empty();
			CDN.Empty();
			Headers.Empty();
			AdaptationSetCacheTag = 0;
			DVBweight = 1;
			DVBpriority = 1;
		}
	};
}
