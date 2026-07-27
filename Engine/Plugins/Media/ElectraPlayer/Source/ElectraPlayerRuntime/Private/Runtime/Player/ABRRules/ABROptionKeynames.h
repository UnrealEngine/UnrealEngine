// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlayerCore.h"

namespace Electra
{
namespace ABR
{
	//! (int) HTTP status code if returned by CDN for any segment request will take that stream permanently offline.
	const FName OptionKeyABR_CDNSegmentDenyHTTPStatus(TEXT("abr:cdn_deny_httpstatus"));
}
} // namespace Electra


